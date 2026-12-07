"""Zhihu's official discovery, answer summaries, Zhida, and account authorization."""

from __future__ import annotations

import json
import re
import time
from dataclasses import dataclass, field
from urllib.parse import parse_qsl, urlencode, urlsplit

import httpx

from ..core import ConnectorError


DATA_ORIGIN = "https://developer.zhihu.com"
OAUTH_ORIGIN = "https://openapi.zhihu.com"
MAX_RESPONSE = 2 * 1024 * 1024
MAX_ANSWERS = 6
ZHIDA_MODELS = ("zhida-fast-1p5", "zhida-thinking-1p5", "zhida-agent")
_QUESTION_PATH = re.compile(r"/question/([1-9][0-9]{0,23})(?:/answer/([1-9][0-9]{0,23}))?/?")
_CONTENT_PATH = re.compile(r"/(answer|pin|zvideo)/([1-9][0-9]{0,23})/?")
_ARTICLE_PATH = re.compile(r"/p/([1-9][0-9]{0,23})/?")
_STATE = re.compile(r"[A-Za-z0-9_-]{32,128}")
_VISIBLE_ASCII = re.compile(r"[!-~]{1,4096}")
_TEXT_CONTROL = re.compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]")


def _upstream_error(code: object) -> ConnectorError:
    code = str(code)
    if code in {"401", "403", "20001", "30003", "invalid_token", "invalid_grant", "invalid_client"}:
        return ConnectorError("permission_denied")
    if code in {"429", "30001", "30002", "rate_limit_exceeded"}:
        return ConnectorError("rate_limited")
    if code in {"400", "10001", "invalid_request"}:
        return ConnectorError("invalid_input")
    return ConnectorError("unavailable")


def _object(value: object) -> dict:
    if not isinstance(value, dict):
        raise ConnectorError("invalid_response")
    return value


def _items(data: dict) -> list[dict]:
    items = data.get("Items")
    if not isinstance(items, list):
        raise ConnectorError("invalid_response")
    return [_object(item) for item in items]


def _clean(value: object, limit: int) -> str:
    if not isinstance(value, str):
        return ""
    return " ".join(_TEXT_CONTROL.sub("", value).split())[:limit]


def _question_link(value: object) -> tuple[str, str | None] | None:
    if not isinstance(value, str) or len(value) > 4096:
        return None
    try:
        parts = urlsplit(value)
    except ValueError:
        return None
    if parts.scheme != "https" or parts.netloc.lower() not in {"zhihu.com", "www.zhihu.com"}:
        return None
    match = _QUESTION_PATH.fullmatch(parts.path)
    return (match[1], match[2]) if match else None


def _question_url(question: str) -> str:
    return f"https://www.zhihu.com/question/{question}"


def _content_link(value: object) -> str:
    question = _question_link(value)
    if question:
        base = _question_url(question[0])
        return base + f"/answer/{question[1]}" if question[1] else base
    if not isinstance(value, str) or len(value) > 4096:
        return ""
    try:
        parts = urlsplit(value)
    except ValueError:
        return ""
    if parts.scheme != "https":
        return ""
    if parts.netloc.lower() in {"zhihu.com", "www.zhihu.com"} and _CONTENT_PATH.fullmatch(parts.path):
        return "https://www.zhihu.com" + parts.path.rstrip("/")
    if parts.netloc.lower() == "zhuanlan.zhihu.com" and _ARTICLE_PATH.fullmatch(parts.path):
        return "https://zhuanlan.zhihu.com" + parts.path.rstrip("/")
    return ""


def _request(transport: httpx.BaseTransport | None, origin: str, method: str, path: str,
             *, timeout: float = 30, **options) -> dict:
    try:
        with httpx.Client(base_url=origin, transport=transport, trust_env=False,
                          follow_redirects=False, timeout=httpx.Timeout(timeout, connect=5)) as client:
            with client.stream(method, path, **options) as response:
                if not response.is_success:
                    raise _upstream_error(response.status_code)
                body = bytearray()
                for chunk in response.iter_bytes():
                    if len(body) + len(chunk) > MAX_RESPONSE:
                        raise ConnectorError("invalid_response")
                    body.extend(chunk)
    except (httpx.HTTPError, UnicodeEncodeError):
        raise ConnectorError("network_error") from None
    try:
        payload = json.loads(body)
    except (ValueError, RecursionError):
        raise ConnectorError("invalid_response") from None
    return _object(payload)


class ZhihuConnector:
    id = "zhihu"
    label = "知乎"
    capabilities = ("discovery", "answers", "ask", "collections")

    def __init__(self, access_secret: str, *, transport: httpx.BaseTransport | None = None,
                 model: str = "zhida-fast-1p5"):
        if model not in ZHIDA_MODELS:
            raise ConnectorError("invalid_input")
        self._secret = access_secret.strip() if isinstance(access_secret, str) else ""
        self._transport = transport
        self._model = model

    def _data(self, method: str, path: str, *, oauth_token: str | None = None, **options) -> dict:
        if not _VISIBLE_ASCII.fullmatch(self._secret):
            raise ConnectorError("not_configured")
        headers = {
            "Authorization": "Bearer " + self._secret,
            "Content-Type": "application/json",
            "X-Request-Timestamp": str(int(time.time())),
        }
        if oauth_token is not None:
            headers["X-OAuth-Token"] = oauth_token
        result = _request(self._transport, DATA_ORIGIN, method, path, headers=headers, **options)
        if "error" in result:
            raise _upstream_error(_object(result["error"]).get("code"))
        code = result.get("Code", result.get("code", 0))
        if str(code) != "0":
            raise _upstream_error(code)
        return result

    def discover(self, query: str = "") -> list[dict]:
        """Return a bounded list of unique, canonical Zhihu questions."""
        if not isinstance(query, str):
            raise ConnectorError("invalid_input")
        query = query.strip()
        if query and (not 2 <= len(query) <= 100 or _TEXT_CONTROL.search(query)):
            raise ConnectorError("invalid_input")
        if query:
            payload = self._data("GET", "/api/v1/content/zhihu_search", params={"Query": query, "Count": 10})
        else:
            payload = self._data("GET", "/api/v1/content/hot_list", params={"Limit": 20})
        questions = {}
        for row in _items(_object(payload.get("Data")))[:20]:
            link = _question_link(row.get("Url"))
            title = _clean(row.get("Title"), 300)
            if not link or not title:
                continue
            question_id, answer_id = link
            if question_id in questions and answer_id:
                continue
            questions[question_id] = {"id": question_id, "title": title, "url": _question_url(question_id),
                                      "summary": _clean(row.get("Summary") or row.get("ContentText"), 700)}
        return list(questions.values())

    def answers(self, question_url: str, question_title: str) -> list[dict]:
        """Retrieve the question's source excerpts with the upstream pagination cursor."""
        question = _question_link(question_url)
        if not question or question[1]:
            raise ConnectorError("invalid_input")
        title = _clean(question_title, 300)
        question_id = question[0]
        origin = _question_url(question_id)
        found = {}
        offset = 0
        for _ in range(3):
            result = self._data("GET", "/api/v1/content/question_answers",
                                params={"QuestionUrl": origin, "Offset": offset, "Limit": 10})
            data = _object(result.get("Data"))
            for row in _items(data)[:10]:
                link = _question_link(row.get("Url"))
                summary = _clean(row.get("Summary"), 1200)
                if not link or link[0] != question_id or not link[1] or not summary:
                    continue
                answer_id = link[1]
                found.setdefault(answer_id, {
                    "id": "answer:" + answer_id,
                    "title": _clean(row.get("Title"), 300) or (title + " · 回答" if title else "知乎回答"),
                    "url": f"{origin}/answer/{answer_id}",
                    "summary": summary,
                    "author": _clean(row.get("AuthorName"), 160),
                    "relation": "answer",
                })
                if len(found) == MAX_ANSWERS:
                    return list(found.values())
            paging = _object(data.get("Paging"))
            if paging.get("IsEnd") is True:
                break
            next_offset = paging.get("NextOffset")
            if paging.get("IsEnd") is not False or type(next_offset) is not int or next_offset <= offset:
                raise ConnectorError("invalid_response")
            offset = next_offset
        return list(found.values())

    def ask(self, question: str) -> str:
        """Return only Zhida's answer text."""
        if not isinstance(question, str):
            raise ConnectorError("invalid_input")
        question = question.strip()
        if not 2 <= len(question) <= 2000 or _TEXT_CONTROL.search(question):
            raise ConnectorError("invalid_input")
        result = self._data("POST", "/v1/chat/completions", timeout=90, json={
            "model": self._model,
            "messages": [{"role": "user", "content": question}],
            "stream": False,
        })
        choices = result.get("choices")
        if not isinstance(choices, list) or not choices:
            raise ConnectorError("invalid_response")
        first = _object(choices[0])
        text = _object(first.get("message")).get("content")
        if (first.get("finish_reason") not in (None, "stop") or not isinstance(text, str)
                or not 1 <= len(text.strip()) <= 10000 or _TEXT_CONTROL.search(text)):
            raise ConnectorError("invalid_response")
        return text.strip()

    def personal_collections(self, token: OAuthToken | str) -> list[dict]:
        """Return recent visible collections for this delegated account only."""
        result = self._data("GET", "/api/v1/user/collections", oauth_token=_token_value(token),
                            params={"Limit": 20})
        found = {}
        for row in _items(_object(result.get("Data")))[:20]:
            url = _content_link(row.get("Url"))
            title = _clean(row.get("Title"), 300)
            if not url or not title:
                continue
            author = row.get("Author")
            found.setdefault(url, {"url": url, "title": title, "summary": _clean(row.get("Summary"), 700),
                                   "author": _clean(author.get("Name"), 160) if isinstance(author, dict) else ""})
        return list(found.values())


@dataclass(frozen=True)
class OAuthToken:
    access_token: str = field(repr=False)
    expires_in: int
    token_type: str = "Bearer"


def _token_value(token: OAuthToken | str) -> str:
    value = token.access_token if isinstance(token, OAuthToken) else token
    if not isinstance(value, str) or not _VISIBLE_ASCII.fullmatch(value):
        raise ConnectorError("authorization_required")
    return value


def _oauth_response(payload: dict) -> dict:
    if "error" in payload:
        error = payload["error"]
        raise _upstream_error(error.get("code") if isinstance(error, dict) else error)
    code = payload.get("code", 0)
    if str(code) not in {"0", "20000"}:
        raise _upstream_error(code)
    return _object(payload.get("data", payload))


class ZhihuOAuth:
    """Account link primitives. The receiver owns state, browser session, and token storage."""

    def __init__(self, app_id: str, app_key: str, redirect_uri: str,
                 *, transport: httpx.BaseTransport | None = None):
        if any(not isinstance(value, str) or not _VISIBLE_ASCII.fullmatch(value)
               for value in (app_id, app_key, redirect_uri)):
            raise ConnectorError("invalid_input")
        try:
            parsed = urlsplit(redirect_uri)
            reserved = {name for name, _ in parse_qsl(parsed.query, keep_blank_values=True)}
        except ValueError:
            raise ConnectorError("invalid_input") from None
        if (parsed.scheme != "https" or not parsed.hostname
                or parsed.username is not None or parsed.password is not None or parsed.fragment
                or {"authorization_code", "code", "state", "error"} & reserved):
            raise ConnectorError("invalid_input")
        self._app_id = app_id
        self._app_key = app_key
        self._redirect_uri = redirect_uri
        self._transport = transport

    def authorization_url(self, state: str) -> str:
        """Return the provider authorization URL with the receiver's single-use state."""
        if not isinstance(state, str) or not _STATE.fullmatch(state):
            raise ConnectorError("invalid_input")
        query = urlencode({"redirect_uri": self._redirect_uri, "app_id": self._app_id,
                           "response_type": "code", "state": state})
        return f"{OAUTH_ORIGIN}/authorize?{query}"

    def exchange(self, code: str) -> OAuthToken:
        """Exchange a code after the receiver validates returned state and browser session."""
        if not isinstance(code, str) or not _VISIBLE_ASCII.fullmatch(code):
            raise ConnectorError("invalid_input")
        payload = _oauth_response(_request(self._transport, OAUTH_ORIGIN, "POST", "/access_token", data={
            "app_id": self._app_id,
            "app_key": self._app_key,
            "grant_type": "authorization_code",
            "redirect_uri": self._redirect_uri,
            "code": code,
        }))
        token, kind, lifetime = (payload.get(key) for key in ("access_token", "token_type", "expires_in"))
        if (not isinstance(token, str) or not _VISIBLE_ASCII.fullmatch(token)
                or not isinstance(kind, str) or kind.lower() != "bearer"
                or type(lifetime) is not int or not 0 < lifetime < 2**63):
            raise ConnectorError("invalid_response")
        return OAuthToken(token, lifetime)

    def identity(self, token: OAuthToken | str) -> dict[str, str]:
        """Read the minimum display identity when the Zhihu app can call /user."""
        payload = _oauth_response(_request(self._transport, OAUTH_ORIGIN, "GET", "/user", headers={
            "Authorization": "Bearer " + _token_value(token),
        }))
        identifier = payload.get("uid")
        if type(identifier) is int:
            identifier = str(identifier)
        if not isinstance(identifier, str) or not re.fullmatch(r"[1-9][0-9]{0,18}", identifier):
            raise ConnectorError("invalid_response")
        return {"id": identifier, "name": _clean(payload.get("fullname"), 160)}
