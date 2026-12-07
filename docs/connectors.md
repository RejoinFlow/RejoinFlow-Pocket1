# Pocket1 平台连接器

连接器在接收端接入平台。接收端核对当前续行账号和设备归属，读取允许使用的内容，把问题、参考材料和回答映射到设备已有的题卡和对话。Pocket1 使用原有的设备绑定同步，平台密钥和用户授权由接收端管理。

```text
手机或网页 → 续行账号和平台授权 → 接收端的连接器
                                      ↓
                                Pocket1 题卡和对话
```

## 在现有接收端使用知乎

1. 用手机或电脑登录续行接收端，配对 Pocket1。
2. 接收端管理员配置有权限的知乎开放平台 Access Secret，以提供公开选题、参考答案和直答。[知乎开放平台](https://developer.zhihu.com/profile)
3. 在现有续行接收端的「探索」选择题目，找到「推送到墨水屏 Action」，勾选设备后选「保存推送设备」。同步后从设备 Action 打开该题。启用「用知乎探索替换 OC」时，设备也会同步可浏览的问题列表。
4. 在现有接收端的「阅读 → 知乎 → 知乎账号」可以另行连接个人开放平台 Access Secret。凭据具有相应权限时，可读取个人关注或最近收藏。续行保存的关键词订阅和关注题目由续行账号管理。[设备与接收端契约](CONTRACT.md#知乎选题与回答草稿)

| 凭据或状态 | 用途 |
| --- | --- |
| 续行登录 | 访问自己的工作区、笔记和已配对设备 |
| 设备绑定 | 让 Pocket1 以自己的设备身份上传录音并接收内容 |
| 知乎应用 Access Secret | 按应用权限请求公开内容和直答 |
| 知乎 OAuth 授权 | 建立当前续行账号与知乎身份的关联，后续能力以实际获得的权限为准 |

## 从选题到设备上的回答

- 「探索」用于浏览知乎问题。按 REC 记录观点时，固件会保留当前题目，用这道题作为新 Spark 的来源。
- 「看山」用于语音提问。在已显示的看山页面按住 REC，松手后等待转写和回答。短按 Action 打开选中的对话，用侧键翻页。
- 「Action」打开接收端明确推送到本设备的题目或任务。推送题卡、设备同步和实际打开属于不同状态。应在设备看到题目后再检查录音的归属。
- 回答摘要与直答问答分别通过相应接口读取。自己录下的观点保存为 Spark。带来源的问题和回答可在知乎原页继续阅读。正文能否通过连接器提供取决于知乎接口和账号权限。

[知乎问题回答接口](https://developer.zhihu.com/docs?key=question_answers) · [知乎直答接口](https://developer.zhihu.com/docs?key=zhida)

## 把连接器挂到接收端

准备 Python 3.11 或更新版本。在仓库根目录安装 Python 包，并运行离线测试。

```powershell
python -m pip install -e './connectors[web]'
python -m unittest discover -s connectors/tests
```

接收端可用 `pocket_connectors.core.ConnectorRegistry` 注册 `pocket_connectors.providers.zhihu.ZhihuConnector`。由接收端提供自己的知乎应用 Access Secret。`pocket_connectors.receiver.RejoinFlowReceiver` 使用已登录续行账号的凭据，读取该账号可用的知乎题目和已配对设备，选择知乎入口，或把已核对的问题推送给一台指定设备。

在已有 FastAPI 应用中挂载可选路由。下例中的 `app` 是已有应用，`current_user` 是接收端原有的认证依赖，返回稳定的续行账号 ID 字符串。示例通过服务端环境变量读取开放平台凭据和续行接收端 HTTPS 地址。

```python
import os

from fastapi import Depends
from pocket_connectors.core import ConnectorRegistry
from pocket_connectors.providers.zhihu import ZhihuConnector
from pocket_connectors.receiver import RejoinFlowReceiver
from pocket_connectors.web import connector_router

registry = ConnectorRegistry(ZhihuConnector(os.environ["ZHIHU_ACCESS_SECRET"]))
receiver = RejoinFlowReceiver(os.environ["REJOINFLOW_RECEIVER_ORIGIN"])

# If the existing dependency returns an account object, pass an adapter:
# def pocket_owner(account=Depends(current_user)):
#     return account.id

app.include_router(
    connector_router(registry, receiver, current_user),
    prefix="/api/pocket/connectors",
)
```

同源 PWA 使用现有的 `Authorization: Bearer` 访问接收端。下表的路径均相对于 `/api/pocket/connectors`。

| 方法与路径 | 用途 |
| --- | --- |
| `GET /` | 查询已注册平台及能力 |
| `GET /{provider}/questions?query=…` | 浏览公开选题或按关键词查询 |
| `GET /{provider}/answers?url=…&title=…` | 读取指定问题的回答摘要 |
| `POST /{provider}/ask` | 提交 `{"question":"…"}` 请求问答 |
| `GET /zhihu/devices` | 列出当前续行账号可用的设备 |
| `POST /zhihu/activate` | 把知乎设为当前连接器入口 |
| `POST /zhihu/push` | 提交 `{"questionId":"…","deviceId":"…"}`，将已核对的问题放入指定设备的 Action |
| `GET /zhihu/collections` | 在 PWA 读取本账号授权的最近收藏，需有效 OAuth 绑定和知乎开放平台权限 |

推送需要题目已进入同一续行账号的接收端记录，并选定已配对设备。推送成功表示接收端已接收安排。设备是否同步和打开，分别按现有回执核对。

## 启用知乎 OAuth

Access Secret、OAuth App Key 和数据库加密密钥由接收端的环境配置或服务端密钥管理器提供。测试使用固定的模拟凭据。授权数据库需要放在接收端可写的持久化目录。


1. 向知乎申请应用，确认有 OAuth 和用户身份接口权限，登记接收端的完整 HTTPS 回调 `/api/pocket/connectors/zhihu/oauth/callback`。授权流程使用知乎提供的 App ID 和 App Key。[知乎 OAuth 文档](https://developer.zhihu.com/docs?key=zhihu_oauth_integrated)
2. 在接收端用 `pocket_connectors.providers.zhihu.ZhihuOAuth` 配置应用和回调，并创建 `pocket_connectors.oauth.OAuthLinks(database_path, encryption_key)`。使用接收端持有的独立 Fernet 密钥。配置反向代理，让 OAuth 回调的访问日志省略查询字符串，避免记录授权码和 `state`。
3. 构造 `connector_router` 时传入 `oauth=…` 和 `links=…`。接收端在自己的网页或 PWA 添加授权入口，由登录后的页面发起 `POST /zhihu/oauth/start`，再打开返回的知乎官方授权页。
4. 回调 `GET /zhihu/oauth/callback` 核对本次授权的 `state`，取得知乎身份并记录到发起授权的续行账号。缺少或不匹配的 `state` 会拒绝绑定。应用正式启用前，先验证知乎能回传本次请求的 `state`。
5. 网页用 `GET /zhihu/oauth` 查询当前账号的连接状态，用 `DELETE /zhihu/oauth` 断开。有权限的应用可通过 `GET /zhihu/collections` 读取该用户的最近收藏。此调用同时使用服务端知乎应用 Access Secret 和该用户的 OAuth 凭据。要在设备上接续其中的问题，先让接收端核对问题，再按原有题卡流程推送。

下面是启用 OAuth 时的服务端配置示例。将上面的路由挂载改为使用 `oauth` 和 `links`。

```python
from pocket_connectors.oauth import OAuthLinks
from pocket_connectors.providers.zhihu import ZhihuOAuth

oauth = ZhihuOAuth(
    os.environ["POCKET_ZHIHU_OAUTH_APP_ID"],
    os.environ["POCKET_ZHIHU_OAUTH_APP_KEY"],
    os.environ["POCKET_ZHIHU_OAUTH_REDIRECT_URI"],
)
links = OAuthLinks(
    os.environ["POCKET_CONNECTOR_OAUTH_DB_PATH"],
    os.environ["POCKET_CONNECTOR_FERNET_KEY"],
)
app.include_router(
    connector_router(registry, receiver, current_user, oauth=oauth, links=links),
    prefix="/api/pocket/connectors",
)
```

OAuth 开始和回调由同一个 HTTPS 站点处理，使浏览器能带回授权时设定的会话 Cookie。有多个接收端实例时，开始和回调需要访问同一个 SQLite 授权库。

新接口适合接入已有接收端。接续已有网页时，需要在它自己的设置页加入授权入口和连接状态。现有网页的个人 Access Secret 入口遵循上文的独立流程。

## 接入其他平台

为每个平台分配稳定的 provider ID，通过 `ConnectorRegistry.register()` 注册。平台按支持范围实现 `discover`（发现）、`answers`（读取参考）、`ask`（问答）和 `personal_collections`（授权收藏），按实际能力提供接口。跨平台记录保留平台 ID、原对象 ID 和原始链接，便于回到出处。接收端按登录账号和授权范围读取个人内容。

新的内容来源可以复用同一套设备题卡和对话。增加设备上的新栏目或修改栏位顺序时，使用接收端已有的连接器配置及兼容的设备协议。[设备与接收端契约](CONTRACT.md)
