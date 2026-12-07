"""Register providers by capability without coupling them to local devices."""

import re
from typing import Literal, NotRequired, Protocol, TypedDict


class Question(TypedDict):
    id: str
    url: str
    title: str
    summary: str


class Answer(TypedDict):
    url: str
    summary: str
    author: NotRequired[str]
    title: NotRequired[str]


Capability = Literal["discovery", "answers", "ask", "collections"]


class ConnectorError(ValueError):
    def __init__(self, code: str):
        self.code = code
        super().__init__(code)


class Connector(Protocol):
    @property
    def id(self) -> str: ...
    @property
    def label(self) -> str: ...
    @property
    def capabilities(self) -> tuple[Capability, ...]: ...


class ConnectorRegistry:
    def __init__(self, *providers: Connector):
        self._providers: dict[str, Connector] = {}
        for provider in providers:
            self.register(provider)

    def register(self, provider: Connector) -> None:
        if (not re.fullmatch(r"[a-z][a-z0-9-]{0,31}", provider.id)
                or provider.id in self._providers
                or not provider.label.strip()):
            raise ValueError("Invalid or duplicate provider")
        methods = {"discovery": "discover", "answers": "answers", "ask": "ask",
                   "collections": "personal_collections"}
        if not provider.capabilities or len(set(provider.capabilities)) != len(provider.capabilities):
            raise ValueError("Invalid provider capabilities")
        for capability in provider.capabilities:
            if capability not in methods or not callable(getattr(provider, methods[capability], None)):
                raise ValueError("Missing implementation for provider capability")
        self._providers[provider.id] = provider

    def catalog(self) -> list[dict]:
        return [dict(id=provider.id, label=provider.label, capabilities=list(provider.capabilities))
                for provider in self._providers.values()]

    def _get(self, provider_id: str, capability: Capability):
        provider = self._providers.get(provider_id)
        if provider is None:
            raise ConnectorError("unknown_provider")
        if capability not in provider.capabilities:
            raise ConnectorError("unsupported_capability")
        return provider

    def discover(self, provider_id: str, query: str = "") -> list[Question]:
        return self._get(provider_id, "discovery").discover(query)

    def answers(self, provider_id: str, url: str, title: str) -> list[Answer]:
        return self._get(provider_id, "answers").answers(url, title)

    def ask(self, provider_id: str, question: str) -> str:
        return self._get(provider_id, "ask").ask(question)

    def collections(self, provider_id: str, access_token: str) -> list[Answer]:
        return self._get(provider_id, "collections").personal_collections(access_token)
