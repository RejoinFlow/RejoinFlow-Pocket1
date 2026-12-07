"""Persist one-time browser authorization and account-scoped encrypted grants."""

import hashlib
import secrets
import sqlite3
import time
from contextlib import closing
from dataclasses import dataclass

from cryptography.fernet import Fernet, InvalidToken

from .core import ConnectorError


@dataclass(frozen=True)
class AccountLink:
    id: str
    name: str
    expires_at: float | None


def _digest(value: str) -> str:
    return hashlib.sha256(value.encode("utf-8")).hexdigest()


class OAuthLinks:
    def __init__(self, database_path, encryption_key: bytes | str, *, clock=time.time):
        if str(database_path) == ":memory:":
            raise ValueError("OAuthLinks needs a persistent SQLite file")
        self._database = database_path
        self._cipher = Fernet(encryption_key)
        self._clock = clock
        with closing(self._connect()) as db:
            db.executescript("""
                CREATE TABLE IF NOT EXISTS pocket_oauth_requests (
                    provider TEXT NOT NULL, owner TEXT NOT NULL,
                    state TEXT NOT NULL UNIQUE, browser TEXT NOT NULL,
                    expires REAL NOT NULL, claimed INTEGER NOT NULL DEFAULT 0,
                    PRIMARY KEY (provider, owner)
                );
                CREATE TABLE IF NOT EXISTS pocket_oauth_links (
                    provider TEXT NOT NULL, owner TEXT NOT NULL, external_id TEXT NOT NULL,
                    name TEXT NOT NULL, token BLOB NOT NULL, expires REAL,
                    PRIMARY KEY (provider, owner)
                );
            """)

    def _connect(self):
        return sqlite3.connect(self._database, timeout=5)

    def begin(self, provider: str, owner: str) -> tuple[str, str]:
        state, browser = secrets.token_urlsafe(32), secrets.token_urlsafe(32)
        now = self._clock()
        with closing(self._connect()) as db, db:
            db.execute("DELETE FROM pocket_oauth_requests WHERE expires <= ?", (now,))
            db.execute("""
                INSERT INTO pocket_oauth_requests(provider,owner,state,browser,expires)
                VALUES (?, ?, ?, ?, ?)
                ON CONFLICT(provider,owner) DO UPDATE SET state=excluded.state,
                    browser=excluded.browser, expires=excluded.expires, claimed=0
            """, (provider, owner, _digest(state), _digest(browser), now + 600))
        return state, browser

    def claim(self, provider: str, state: str, browser: str) -> str:
        if not state or not browser:
            raise ConnectorError("invalid_oauth_state")
        with closing(self._connect()) as db, db:
            row = db.execute("""
                UPDATE pocket_oauth_requests SET claimed=1
                WHERE provider=? AND state=? AND browser=? AND claimed=0 AND expires>?
                RETURNING owner
            """, (provider, _digest(state), _digest(browser), self._clock())).fetchone()
        if row is None:
            raise ConnectorError("invalid_oauth_state")
        return row[0]

    def complete(self, provider: str, owner: str, state: str, identity: dict, token: str,
                 expires_in: int | None) -> None:
        now = self._clock()
        expires = now + expires_in if expires_in is not None else None
        encrypted_token = self._cipher.encrypt(token.encode("utf-8"))
        with closing(self._connect()) as db, db:
            deleted = db.execute("""
                DELETE FROM pocket_oauth_requests WHERE provider=? AND owner=?
                    AND state=? AND claimed=1 AND expires>?
            """, (provider, owner, _digest(state), now))
            if deleted.rowcount != 1:
                raise ConnectorError("invalid_oauth_state")
            db.execute("""
                INSERT INTO pocket_oauth_links(provider,owner,external_id,name,token,expires)
                VALUES (?, ?, ?, ?, ?, ?)
                ON CONFLICT(provider,owner) DO UPDATE SET external_id=excluded.external_id,
                    name=excluded.name, token=excluded.token, expires=excluded.expires
            """, (provider, owner, identity["id"], identity["name"], encrypted_token, expires))

    def status(self, provider: str, owner: str) -> AccountLink | None:
        with closing(self._connect()) as db:
            row = db.execute("""
                SELECT external_id,name,expires FROM pocket_oauth_links
                WHERE provider=? AND owner=? AND (expires IS NULL OR expires>?)
            """, (provider, owner, self._clock())).fetchone()
        return AccountLink(*row) if row else None

    def access_token(self, provider: str, owner: str) -> str:
        with closing(self._connect()) as db:
            row = db.execute("""
                SELECT token FROM pocket_oauth_links
                WHERE provider=? AND owner=? AND (expires IS NULL OR expires>?)
            """, (provider, owner, self._clock())).fetchone()
        if row is None:
            raise ConnectorError("authorization_required")
        try:
            return self._cipher.decrypt(row[0]).decode("utf-8")
        except (InvalidToken, UnicodeError):
            raise ConnectorError("unavailable") from None

    def disconnect(self, provider: str, owner: str) -> None:
        with closing(self._connect()) as db, db:
            db.execute("DELETE FROM pocket_oauth_requests WHERE provider=? AND owner=?", (provider, owner))
            db.execute("DELETE FROM pocket_oauth_links WHERE provider=? AND owner=?", (provider, owner))
