import json
import sqlite3
import tempfile
import unittest
from contextlib import closing
from pathlib import Path
from types import SimpleNamespace
from urllib.parse import parse_qs, urlsplit

import httpx
from cryptography.fernet import Fernet
from fastapi import FastAPI, Header, HTTPException
from fastapi.testclient import TestClient

from pocket_connectors.core import ConnectorError, ConnectorRegistry
from pocket_connectors.oauth import OAuthLinks
from pocket_connectors.receiver import RejoinFlowReceiver
from pocket_connectors.web import connector_router


PREFIX = "/api/pocket/connectors"
QUESTION = {"id": "123", "title": "怎样读得更深入？",
            "url": "https://www.zhihu.com/question/123", "summary": ""}
_ZHIHU_TEST_GRANT = "fixture-grant-only"


class ExampleProvider:
    id = "fixture"
    label = "示例"
    capabilities = ("discovery",)

    def discover(self, query):
        return [{"id": "1", "title": query, "url": "https://example.org/1", "summary": ""}]


class ZhihuFixture:
    id = "zhihu"
    label = "知乎"
    capabilities = ("discovery", "answers", "ask", "collections")

    def discover(self, query):
        raise AssertionError("The receiver must register the question before a push")

    def answers(self, url, title):
        return [{"url": url + "/answer/7", "title": title, "summary": "答案摘要"}]

    def ask(self, query):
        return "直答：" + query

    def personal_collections(self, access_token):
        if access_token != _ZHIHU_TEST_GRANT:
            raise AssertionError("Unexpected account token")
        return [{"title": "收藏项", "summary": "", "url": QUESTION["url"]}]


class OAuthFixture:
    exchanges = 0

    def authorization_url(self, state):
        return "https://openapi.zhihu.com/authorize?state=" + state

    def exchange(self, code):
        self.exchanges += 1
        if code != "fixture-code":
            raise ConnectorError("permission_denied")
        return SimpleNamespace(access_token=_ZHIHU_TEST_GRANT, expires_in=600)

    def identity(self, token):
        return {"id": "1234", "name": "授权用户"}


class ReceiverFixture:
    def __init__(self):
        self.seen = set()
        self.requests = []

    def __call__(self, request):
        self.requests.append(request)
        auth = request.headers["Authorization"]
        if auth not in ("Bearer fixture-account", "Bearer another-account"):
            return httpx.Response(401)
        path = request.url.path
        if path == "/api/cloud/zhihu/questions":
            self.seen.add(auth)
            return httpx.Response(200, json={"items": [QUESTION]})
        if path == "/api/cloud/managed-devices":
            return httpx.Response(200, json=[
                {"id": "reader-a", "status": "online", "name": "V3", "hardwareId": "hw-a"},
                {"id": "reader-b", "status": "offline", "name": "V3 B", "hardwareId": "hw-b"},
                {"id": "lost", "status": "offline", "name": "失联", "hardwareId": None},
                {"id": "revoked", "status": "revoked", "name": "解绑", "hardwareId": "hw-c"},
            ])
        if path == "/api/cloud/zhihu/workspaces":
            payload = json.loads(request.content)
            if auth not in self.seen:
                return httpx.Response(404)
            if auth != "Bearer fixture-account" or payload["deviceIds"] != ["reader-a"]:
                return httpx.Response(403)
            if payload["questionId"] != QUESTION["id"]:
                return httpx.Response(404)
            return httpx.Response(200, json={"question": QUESTION, "deviceIds": ["reader-a"], "threadId": "zhq_1"})
        if path == "/api/cloud/app-connectors":
            return httpx.Response(200, json={"connectors": [{"id": "zhihu"}], "version": 7})
        if path == "/api/cloud/app-connectors/specialist":
            if json.loads(request.content) != {"provider": "zhihu", "expectedVersion": 7}:
                return httpx.Response(409)
            return httpx.Response(200, json={"specialist": "zhihu", "version": 8})
        raise AssertionError(path)


def current_user(authorization: str = Header(default="")) -> str:
    try:
        return {"Bearer fixture-account": "owner-1", "Bearer another-account": "owner-2"}[authorization]
    except KeyError:
        raise HTTPException(401, "test_sign_in_required") from None


class ConnectorRoutesTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.db = Path(self.directory.name) / "links.sqlite3"
        self.links = OAuthLinks(self.db, Fernet.generate_key())
        self.provider = OAuthFixture()
        self.remote = ReceiverFixture()
        receiver = RejoinFlowReceiver("https://receiver.example", transport=httpx.MockTransport(self.remote))
        app = FastAPI()
        app.include_router(connector_router(ConnectorRegistry(ZhihuFixture(), ExampleProvider()),
                                           receiver, current_user, oauth=self.provider,
                                           links=self.links), prefix=PREFIX)
        self.client = TestClient(app, base_url="https://pocket.example",
                                 headers={"Authorization": "Bearer fixture-account"})
        self.addCleanup(self.client.close)

    def start(self, client=None):
        response = (client or self.client).post(PREFIX + "/zhihu/oauth/start")
        self.assertEqual(response.status_code, 200, response.text)
        self.assertIn("HttpOnly", response.headers["set-cookie"])
        self.assertIn("Secure", response.headers["set-cookie"])
        return parse_qs(urlsplit(response.json()["authorizationUrl"]).query)["state"][0]

    def callback(self, state=None, *, client=None):
        params = {"authorization_code": "fixture-code"}
        if state:
            params["state"] = state
        return (client or self.client).get(PREFIX + "/zhihu/oauth/callback", params=params,
                                           headers={"Authorization": ""})

    def test_real_receiver_flow_keeps_device_scope_and_question_identity(self):
        self.assertEqual(self.client.get(PREFIX + "/").headers["cache-control"], "private, no-store")
        self.assertEqual(self.client.get(PREFIX + "/zhihu/devices").json()["items"], [
            {"id": "reader-a", "name": "V3", "status": "online"},
            {"id": "reader-b", "name": "V3 B", "status": "offline"},
        ])
        push_url = PREFIX + "/zhihu/push"
        body = {"deviceId": "reader-a", "questionId": "123"}
        self.assertEqual(self.client.post(push_url, json=body).status_code, 404)
        self.assertEqual(self.client.get(PREFIX + "/zhihu/questions?query=reading").json()["items"], [QUESTION])
        result = self.client.post(push_url, json=body)
        self.assertEqual(result.status_code, 202)
        self.assertEqual(result.json(), {"state": "queued", "deviceId": "reader-a",
                                        "threadId": "zhq_1", "question": QUESTION})
        self.assertEqual(self.client.post(push_url, json={**body, "deviceId": "reader-b"}).status_code, 403)
        other = {"Authorization": "Bearer another-account"}
        self.client.get(PREFIX + "/zhihu/questions", headers=other)
        self.assertEqual(self.client.post(push_url, json=body, headers=other).status_code, 403)
        self.assertEqual(self.client.post(PREFIX + "/zhihu/activate").json()["specialist"], "zhihu")

    def test_provider_capabilities_and_receiver_login(self):
        self.assertEqual(self.client.get(PREFIX + "/fixture/questions?query=test").json()["items"][0]["title"], "test")
        self.assertEqual(self.client.get(PREFIX + "/no-provider/questions").status_code, 404)
        self.assertEqual(self.client.post(PREFIX + "/fixture/ask", json={"question": "test"}).status_code, 404)
        self.assertEqual(self.client.post(PREFIX + "/zhihu/ask", json={"question": "test"}).json()["answer"], "直答：test")
        self.assertEqual(self.client.get(PREFIX + "/zhihu/answers", params={
            "url": QUESTION["url"], "title": QUESTION["title"]}).json()["items"][0]["url"], QUESTION["url"] + "/answer/7")
        unauth = {"Authorization": ""}
        self.assertEqual(self.client.get(PREFIX + "/", headers=unauth).status_code, 401)
        self.assertEqual(self.client.post(PREFIX + "/zhihu/oauth/start", headers=unauth).status_code, 401)

    def test_oauth_bound_to_starting_browser_and_owner_with_encrypted_storage(self):
        self.assertEqual(self.client.get(PREFIX + "/zhihu/collections").status_code, 401)
        state = self.start()
        with TestClient(self.client.app, base_url="https://pocket.example") as other_browser:
            self.assertEqual(self.callback(state, client=other_browser).status_code, 400)
        self.assertEqual(self.provider.exchanges, 0)
        callback = self.callback(state)
        self.assertEqual(callback.status_code, 200, callback.text)
        self.assertEqual(callback.headers["referrer-policy"], "no-referrer")
        self.assertEqual(self.callback(state).status_code, 400)
        self.assertEqual(self.provider.exchanges, 1)

        status = self.client.get(PREFIX + "/zhihu/oauth").json()
        self.assertTrue(status["linked"])
        self.assertEqual(status["account"], {"id": "1234", "name": "授权用户"})
        self.assertNotIn(_ZHIHU_TEST_GRANT, str(status))
        self.assertEqual(self.client.get(PREFIX + "/zhihu/collections").json()["items"][0]["title"], "收藏项")
        other = {"Authorization": "Bearer another-account"}
        self.assertFalse(self.client.get(PREFIX + "/zhihu/oauth", headers=other).json()["linked"])
        self.assertEqual(self.client.get(PREFIX + "/zhihu/collections", headers=other).status_code, 401)
        with closing(sqlite3.connect(self.db)) as db:
            stored = db.execute("SELECT token FROM pocket_oauth_links").fetchone()[0]
        self.assertNotIn(_ZHIHU_TEST_GRANT.encode(), stored)
        self.assertEqual(self.client.delete(PREFIX + "/zhihu/oauth").status_code, 204)
        self.assertEqual(self.client.get(PREFIX + "/zhihu/collections").status_code, 401)

    def test_missing_state_and_disconnect_prevent_linking(self):
        self.start()
        self.assertEqual(self.callback().status_code, 400)
        self.assertEqual(self.provider.exchanges, 0)
        state = self.start()
        oversized = "x" * 2050
        invalid = self.client.get(PREFIX + "/zhihu/oauth/callback", params={
            "authorization_code": oversized, "state": state,
        })
        self.assertEqual(invalid.status_code, 400)
        self.assertNotIn(oversized, invalid.text)
        state = self.start()
        self.client.delete(PREFIX + "/zhihu/oauth")
        self.assertEqual(self.callback(state).status_code, 400)
        self.assertFalse(self.client.get(PREFIX + "/zhihu/oauth").json()["linked"])

    def test_pending_link_expires_and_claim_does_not_survive_disconnect(self):
        now = [1000.0]
        links = OAuthLinks(self.db, Fernet.generate_key(), clock=lambda: now[0])
        state, browser = links.begin("zhihu", "owner")
        now[0] += 600
        with self.assertRaisesRegex(ConnectorError, "invalid_oauth_state"):
            links.claim("zhihu", state, browser)
        state, browser = links.begin("zhihu", "owner")
        self.assertEqual(links.claim("zhihu", state, browser), "owner")
        links.disconnect("zhihu", "owner")
        with self.assertRaisesRegex(ConnectorError, "invalid_oauth_state"):
            links.complete("zhihu", "owner", state, {"id": "id", "name": "name"}, "fixture-grant", 10)

    def test_receiver_cannot_forward_bearer_to_redirect(self):
        visited = []

        def redirect(request):
            visited.append(request.url.host)
            return httpx.Response(302, headers={"Location": "https://other.example/collect"})

        receiver = RejoinFlowReceiver("https://receiver.example", transport=httpx.MockTransport(redirect))
        with self.assertRaisesRegex(ConnectorError, "receiver_unavailable"):
            receiver.devices("fixture-account")
        self.assertEqual(visited, ["receiver.example"])
