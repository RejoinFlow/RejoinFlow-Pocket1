"""Mount Pocket connector endpoints in the receiver's existing account API."""

from typing import Annotated, Callable

from fastapi import APIRouter, Depends, Header, HTTPException, Query, Request, Response
from fastapi.responses import PlainTextResponse
from pydantic import BaseModel, ConfigDict, Field

from .core import ConnectorError, ConnectorRegistry
from .oauth import OAuthLinks
from .providers.zhihu import ZhihuOAuth
from .receiver import RejoinFlowReceiver


BROWSER_COOKIE = "__Host-pocket-zhihu-browser"
ERROR_STATUS = {
    "unknown_provider": 404,
    "unsupported_capability": 404,
    "invalid_input": 422,
    "receiver_session_required": 401,
    "receiver_permission_denied": 403,
    "receiver_not_found": 404,
    "receiver_conflict": 409,
    "receiver_invalid_response": 502,
    "receiver_unavailable": 503,
    "invalid_oauth_state": 400,
    "authorization_required": 401,
    "permission_denied": 403,
    "not_configured": 503,
    "rate_limited": 429,
    "unavailable": 503,
}


class Push(BaseModel):
    model_config = ConfigDict(extra="forbid")

    questionId: str = Field(min_length=1, max_length=24)
    deviceId: str = Field(min_length=1, max_length=128)


class Prompt(BaseModel):
    model_config = ConfigDict(extra="forbid")

    question: str = Field(min_length=1, max_length=2000)


def _bearer(authorization: str = Header(default="")) -> str:
    scheme, _, token = authorization.partition(" ")
    if scheme.lower() != "bearer" or not token:
        raise HTTPException(401, "receiver_session_required")
    return token


def _call(func, *args):
    try:
        return func(*args)
    except ConnectorError as error:
        raise HTTPException(ERROR_STATUS.get(error.code, 502), error.code) from None


def _no_cache(response: Response):
    response.headers["Cache-Control"] = "private, no-store"


def connector_router(registry: ConnectorRegistry, receiver: RejoinFlowReceiver, current_user: Callable,
                     *, oauth: ZhihuOAuth | None = None, links: OAuthLinks | None = None) -> APIRouter:
    """current_user validates the receiver session and returns its stable account ID."""
    if (oauth is None) != (links is None):
        raise ValueError("Configure both OAuth client and link storage")
    router = APIRouter(dependencies=[Depends(_no_cache)])
    User = Annotated[str, Depends(current_user)]
    Session = Annotated[str, Depends(_bearer)]

    @router.get("/")
    def catalog(user: User):
        return {"connectors": registry.catalog()}

    @router.get("/{provider}/questions")
    def discover(provider: str, user: User, session: Session, query: str = Query(default="", max_length=120)):
        if provider == "zhihu":
            return {"items": _call(receiver.questions, session, query)}
        return {"items": _call(registry.discover, provider, query)}

    @router.get("/{provider}/answers")
    def answers(provider: str, user: User, url: str = Query(max_length=4096), title: str = Query(max_length=300)):
        return {"items": _call(registry.answers, provider, url, title)}

    @router.post("/{provider}/ask")
    def ask(provider: str, body: Prompt, user: User):
        return {"answer": _call(registry.ask, provider, body.question)}

    @router.get("/zhihu/devices")
    def devices(user: User, session: Session):
        return {"items": _call(receiver.devices, session)}

    @router.post("/zhihu/push", status_code=202)
    def push(body: Push, user: User, session: Session):
        return _call(receiver.push_question, session, body.questionId, body.deviceId)

    @router.post("/zhihu/activate")
    def activate(user: User, session: Session):
        return _call(receiver.activate, session, "zhihu")

    if oauth is not None and links is not None:
        _install_oauth(router, User, oauth, links, registry)

    return router


def _install_oauth(router, User, oauth, links, registry):
    @router.post("/zhihu/oauth/start")
    def start(response: Response, user: User):
        state, nonce = links.begin("zhihu", user)
        url = _call(oauth.authorization_url, state)
        response.set_cookie(BROWSER_COOKIE, nonce, secure=True, httponly=True,
                            samesite="lax", path="/", max_age=600)
        return {"authorizationUrl": url}

    @router.get("/zhihu/oauth/callback", response_class=PlainTextResponse)
    def callback(request: Request):
        states = request.query_params.getlist("state")
        codes = request.query_params.getlist("authorization_code")
        message = "知乎账号已授权，可以返回续行。"
        status_code = 200
        try:
            if len(states) != 1 or len(codes) != 1 or not (0 < len(states[0]) <= 256 and 0 < len(codes[0]) <= 2048):
                raise ConnectorError("invalid_oauth_state")
            state = states[0]
            owner = links.claim("zhihu", state, request.cookies.get(BROWSER_COOKIE, ""))
            token = oauth.exchange(codes[0])
            identity = oauth.identity(token)
            links.complete("zhihu", owner, state, identity, token.access_token, token.expires_in)
        except ConnectorError as error:
            status_code = ERROR_STATUS.get(error.code, 502)
            message = "知乎授权未完成，请回到续行重试。" if error.code != "invalid_oauth_state" else "授权流程已失效，请回到续行重新开始。"
        response = PlainTextResponse(message, status_code=status_code, headers={
            "Cache-Control": "private, no-store", "Referrer-Policy": "no-referrer",
        })
        response.delete_cookie(BROWSER_COOKIE, secure=True, httponly=True, samesite="lax", path="/")
        return response

    @router.get("/zhihu/oauth")
    def status(user: User):
        account = links.status("zhihu", user)
        return {"linked": account is not None,
                "account": {"id": account.id, "name": account.name} if account else None,
                "expiresAt": account.expires_at if account else None}

    @router.get("/zhihu/collections")
    def collections(user: User):
        token = _call(links.access_token, "zhihu", user)
        return {"items": _call(registry.collections, "zhihu", token)}

    @router.delete("/zhihu/oauth", status_code=204)
    def disconnect(user: User):
        links.disconnect("zhihu", user)
        return Response(status_code=204, headers={"Cache-Control": "private, no-store"})
