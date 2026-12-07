import json
import unittest
from urllib.parse import parse_qs, urlsplit

import httpx

from pocket_connectors.core import ConnectorError
from pocket_connectors.providers.zhihu import OAuthToken, ZhihuConnector, ZhihuOAuth


def response(items, **fields):
    return httpx.Response(200, json={"Code": 0, "Data": {"Items": items, **fields}})


class ZhihuConnectorTest(unittest.TestCase):
    def connector(self, responder):
        def inspect_request(request):
            self.assertEqual(request.url.host, "developer.zhihu.com")
            self.assertEqual(request.headers["Authorization"], "Bearer fixture-secret")
            self.assertTrue(request.headers["X-Request-Timestamp"].isdigit())
            self.assertNotIn("X-OAuth-Token", request.headers)
            return responder(request)

        return ZhihuConnector("fixture-secret", transport=httpx.MockTransport(inspect_request))

    def test_hot_list_uses_only_verified_question_links(self):
        def hot_list(request):
            self.assertEqual(request.url.path, "/api/v1/content/hot_list")
            self.assertEqual(request.url.params["Limit"], "20")
            return response([
                {"Title": "无关回答", "Url": "https://www.zhihu.com/question/42/answer/11"},
                {"Title": "  电子书   适合随身阅读吗？  ", "Url": "https://www.zhihu.com/question/42?utm=fixture",
                 "Summary": "随身阅读"},
                {"Title": "另一条回答", "Url": "https://www.zhihu.com/question/42/answer/12"},
                {"Title": "外部链接", "Url": "https://www.zhihu.com.invalid/question/43"},
                {"Title": "专栏", "Url": "https://zhuanlan.zhihu.com/p/44"},
            ])

        self.assertEqual(self.connector(hot_list).discover(), [{"id": "42", "title": "电子书 适合随身阅读吗？",
                         "url": "https://www.zhihu.com/question/42", "summary": "随身阅读"}])

    def test_search_accepts_parent_question_from_answer(self):
        def search(request):
            self.assertEqual(request.url.path, "/api/v1/content/zhihu_search")
            self.assertEqual(dict(request.url.params), {"Query": "墨水屏", "Count": "10"})
            return response([{"Title": "墨水屏阅读", "Url": "https://www.zhihu.com/question/43/answer/99",
                              "ContentText": "短摘录"}])

        self.assertEqual(self.connector(search).discover("墨水屏"), [{"id": "43", "title": "墨水屏阅读",
                         "url": "https://www.zhihu.com/question/43", "summary": "短摘录"}])

    def test_empty_page_uses_returned_offset_and_filters_wrong_question(self):
        offsets = []

        def answers(request):
            self.assertEqual(request.url.path, "/api/v1/content/question_answers")
            self.assertEqual(request.url.params["QuestionUrl"], "https://www.zhihu.com/question/43")
            offset = request.url.params["Offset"]
            offsets.append(offset)
            if offset == "0":
                return response([], Paging={"IsEnd": False, "NextOffset": 19})
            return response([
                {"Url": "https://www.zhihu.com/question/43/answer/99?utm=fixture", "Summary": " 摘要 "},
                {"Url": "https://www.zhihu.com/question/45/answer/99", "Summary": "不属于本问题"},
            ], Paging={"IsEnd": True})

        self.assertEqual(self.connector(answers).answers("https://zhihu.com/question/43?utm=local", "问题"), [
            {"id": "answer:99", "title": "问题 · 回答", "url": "https://www.zhihu.com/question/43/answer/99",
             "summary": "摘要", "author": "", "relation": "answer"}
        ])
        self.assertEqual(offsets, ["0", "19"])

    def test_bad_pagination_does_not_retry_repeated_cursor(self):
        calls = []

        def answers(request):
            calls.append(request.url)
            return response([], Paging={"IsEnd": False, "NextOffset": 0})

        with self.assertRaises(ConnectorError) as error:
            self.connector(answers).answers("https://www.zhihu.com/question/43", "问题")
        self.assertEqual(error.exception.code, "invalid_response")
        self.assertEqual(len(calls), 1)

    def test_invalid_question_url_never_reaches_upstream(self):
        connector = self.connector(lambda request: self.fail("unexpected upstream call"))
        for url in ("https://www.zhihu.com@other.invalid/question/43", "http://www.zhihu.com/question/43",
                    "https://www.zhihu.com/question/43/answer/99"):
            with self.subTest(url=url), self.assertRaises(ConnectorError) as error:
                connector.answers(url, "问题")
            self.assertEqual(error.exception.code, "invalid_input")

    def test_ask_uses_documented_fields_and_excludes_reasoning(self):
        def ask(request):
            self.assertEqual((request.method, request.url.path), ("POST", "/v1/chat/completions"))
            self.assertEqual(json.loads(request.content), {"model": "zhida-fast-1p5", "stream": False,
                              "messages": [{"role": "user", "content": "如何安排阅读时间？"}]})
            return httpx.Response(200, json={"choices": [{"finish_reason": "stop", "message": {
                "content": "短时间也可以阅读。", "reasoning_content": "内部推理"
            }}]})

        self.assertEqual(self.connector(ask).ask(" 如何安排阅读时间？ "), "短时间也可以阅读。")

    def test_provider_errors_do_not_expose_the_response_body(self):
        for response_body, code in (({"Code": 20001}, "permission_denied"), ({"Code": 30001}, "rate_limited")):
            with self.subTest(code=code), self.assertRaises(ConnectorError) as error:
                self.connector(lambda request: httpx.Response(200, json={**response_body,
                               "Message": "fixture diagnostic should not escape"})).discover()
            self.assertEqual(error.exception.code, code)
            self.assertNotIn("fixture diagnostic", str(error.exception))

    def test_http_unauthorized_is_permission_error(self):
        with self.assertRaises(ConnectorError) as error:
            self.connector(lambda request: httpx.Response(401, text="fixture body")).discover()
        self.assertEqual(error.exception.code, "permission_denied")

    def test_collections_require_both_credentials_and_filter_content_links(self):
        calls = []

        def collections(request):
            self.assertEqual(request.url.path, "/api/v1/user/collections")
            self.assertEqual(request.url.params["Limit"], "20")
            self.assertEqual(request.headers["Authorization"], "Bearer fixture-secret")
            self.assertEqual(request.headers["X-OAuth-Token"], "fixture-delegated")
            self.assertTrue(request.headers["X-Request-Timestamp"].isdigit())
            calls.append(request.url)
            return response([
                {"Title": "墨水屏文章", "Url": "https://zhuanlan.zhihu.com/p/21?utm=fixture", "Summary": "摘录",
                 "Author": {"Name": "作者", "Headline": "无需公开"}},
                {"Title": "不能作为知乎内容", "Url": "https://zhuanlan.zhihu.com.invalid/p/22"},
            ])

        client = ZhihuConnector("fixture-secret", transport=httpx.MockTransport(collections))
        with self.assertRaises(ConnectorError) as error:
            client.personal_collections("")
        self.assertEqual(error.exception.code, "authorization_required")
        self.assertEqual(calls, [])
        self.assertEqual(client.personal_collections(OAuthToken("fixture-delegated", 3600)), [
            {"title": "墨水屏文章", "url": "https://zhuanlan.zhihu.com/p/21", "summary": "摘录", "author": "作者"},
        ])
        self.assertEqual(len(calls), 1)


class ZhihuOAuthTest(unittest.TestCase):
    redirect = "https://receiver.invalid/oauth/zhihu/callback?app=pocket"

    def test_authorize_exchange_and_identity_keep_credentials_separate(self):
        calls = []

        def oauth(request):
            calls.append(request.url.path)
            self.assertEqual(request.url.host, "openapi.zhihu.com")
            self.assertNotIn("X-Request-Timestamp", request.headers)
            if request.url.path == "/access_token":
                self.assertEqual(request.method, "POST")
                self.assertNotIn("Authorization", request.headers)
                self.assertEqual(request.headers["content-type"], "application/x-www-form-urlencoded")
                self.assertEqual(parse_qs(request.content.decode()), {"app_id": ["fixture-app-id"],
                                 "app_key": ["fixture-app-key"], "grant_type": ["authorization_code"],
                                 "redirect_uri": [self.redirect], "code": ["fixture-code"]})
                return httpx.Response(200, json={"code": 20000, "data": {"access_token": "fixture-user-token",
                                      "expires_in": 3600, "token_type": "Bearer"}})
            self.assertEqual((request.method, request.url.path), ("GET", "/user"))
            self.assertEqual(request.headers["Authorization"], "Bearer fixture-user-token")
            return httpx.Response(200, json={"uid": 9007199254740993, "fullname": "  读者  ",
                                  "phone_no": "private", "email": "private"})

        client = ZhihuOAuth("fixture-app-id", "fixture-app-key", self.redirect, transport=httpx.MockTransport(oauth))
        state = "local_oauth_state_fixture_0123456789"
        authorization = urlsplit(client.authorization_url(state))
        self.assertEqual((authorization.netloc, authorization.path), ("openapi.zhihu.com", "/authorize"))
        self.assertEqual(parse_qs(authorization.query), {"app_id": ["fixture-app-id"],
                         "redirect_uri": [self.redirect], "response_type": ["code"], "state": [state]})
        token = client.exchange("fixture-code")
        self.assertEqual(token.expires_in, 3600)
        self.assertNotIn("fixture-user-token", repr(token))
        self.assertEqual(client.identity(token), {"id": "9007199254740993", "name": "读者"})
        self.assertEqual(calls, ["/access_token", "/user"])

    def test_rejects_insecure_callback_and_invalid_credential_input(self):
        for callback in ("http://receiver.invalid/callback", "https://pass@receiver.invalid/callback",
                         "https://receiver.invalid/callback?state=x", "https://receiver.invalid/callback#frag"):
            with self.subTest(callback=callback), self.assertRaises(ConnectorError):
                ZhihuOAuth("fixture-id", "fixture-key", callback)
        client = ZhihuOAuth("fixture-id", "fixture-key", self.redirect,
                            transport=httpx.MockTransport(lambda request: self.fail("unexpected upstream call")))
        with self.assertRaises(ConnectorError):
            client.authorization_url("")
        with self.assertRaises(ConnectorError):
            client.exchange("\r\ninvalid")


if __name__ == "__main__":
    unittest.main()
