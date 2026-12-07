"""Call the established receiver API with the current Pocket user's session."""

import re
from urllib.parse import urlsplit

import httpx

from .core import ConnectorError, Question


class RejoinFlowReceiver:
    def __init__(self, origin: str, *, transport: httpx.BaseTransport | None = None):
        parsed = urlsplit(origin)
        if (parsed.scheme not in ("http", "https") or not parsed.hostname
                or parsed.username is not None or parsed.password is not None
                or parsed.path not in ("", "/") or parsed.query or parsed.fragment
                or (parsed.scheme == "http" and parsed.hostname not in ("localhost", "127.0.0.1", "::1"))):
            raise ValueError("Use a fixed HTTPS receiver origin, or HTTP on loopback")
        self._origin = origin.rstrip("/")
        self._transport = transport

    def _request(self, session: str, method: str, path: str, **kwargs):
        if not re.fullmatch(r"[!-~]{1,4096}", session):
            raise ConnectorError("receiver_session_required")
        try:
            with httpx.Client(base_url=self._origin, timeout=12, transport=self._transport,
                              follow_redirects=False, trust_env=False) as client:
                response = client.request(method, path, headers={"Authorization": "Bearer " + session}, **kwargs)
        except httpx.HTTPError:
            raise ConnectorError("receiver_unavailable") from None
        error = {
            401: "receiver_session_required", 403: "receiver_permission_denied",
            404: "receiver_not_found", 409: "receiver_conflict",
            422: "invalid_input", 429: "rate_limited",
        }.get(response.status_code)
        if error or not response.is_success:
            raise ConnectorError(error or "receiver_unavailable")
        try:
            return response.json()
        except ValueError:
            raise ConnectorError("receiver_invalid_response") from None

    def questions(self, session: str, query: str = "") -> list[Question]:
        # The receiver remembers official results for the account before a workspace can be pushed.
        data = self._request(session, "GET", "/api/cloud/zhihu/questions", params={"query": query})
        rows = data.get("items") if isinstance(data, dict) else None
        if not isinstance(rows, list):
            raise ConnectorError("receiver_invalid_response")
        return rows

    def devices(self, session: str) -> list[dict]:
        rows = self._request(session, "GET", "/api/cloud/managed-devices")
        if not isinstance(rows, list):
            raise ConnectorError("receiver_invalid_response")
        # Only expose the stable selection ID and display data. The receiver re-checks ownership on push.
        return [
            {key: row[key] for key in ("id", "name", "status")}
            for row in rows if isinstance(row, dict) and isinstance(row.get("id"), str)
            and isinstance(row.get("name"), str) and row.get("hardwareId")
            and row.get("status") in ("online", "offline")
        ]

    def push_question(self, session: str, question_id: str, device_id: str) -> dict:
        if not re.fullmatch(r"[1-9][0-9]{0,23}", question_id) or not re.fullmatch(r"[A-Za-z0-9_-]{1,128}", device_id):
            raise ConnectorError("invalid_input")
        data = self._request(session, "POST", "/api/cloud/zhihu/workspaces",
                             json={"questionId": question_id, "deviceIds": [device_id]})
        question = data.get("question") if isinstance(data, dict) else None
        if (not isinstance(question, dict) or question.get("id") != question_id
                or data.get("deviceIds") != [device_id] or not isinstance(data.get("threadId"), str)):
            raise ConnectorError("receiver_invalid_response")
        return {"state": "queued", "threadId": data["threadId"], "deviceId": device_id, "question": question}

    def activate(self, session: str, provider_id: str) -> dict:
        path = "/api/cloud/app-connectors"
        catalog = self._request(session, "GET", path)
        entries = catalog.get("connectors") if isinstance(catalog, dict) else None
        if not isinstance(entries, list) or type(catalog.get("version")) is not int:
            raise ConnectorError("receiver_invalid_response")
        if not any(isinstance(entry, dict) and entry.get("id") == provider_id for entry in entries):
            raise ConnectorError("unknown_provider")
        return self._request(session, "PUT", path + "/specialist",
                             json={"provider": provider_id, "expectedVersion": catalog["version"]})
