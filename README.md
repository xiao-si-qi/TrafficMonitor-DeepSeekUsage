# TrafficMonitor DeepSeek 用量插件

给 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 用的插件（无需修改软件本体），在任务栏窗口中显示：

| 显示项 | 默认标签 | 示例 |
| --- | --- | --- |
| DeepSeek 今日消耗 | `今日:` | `¥0.12` |
| DeepSeek 近30天消耗（含今日） | `30天:` | `¥3.45` |
| DeepSeek 余额（充值钱包 + 赠送钱包） | `余额:` | `¥235.08` |
| DeepSeek 峰谷时段 | `时段:` | `峰时` / `谷时` |

悬停鼠标可看到详细提示（今日/近30天/余额、最后更新时间、刷新失败原因）。右侧菜单的「DeepSeek 用量」子项和插件管理列表中会显示黑色鲸鱼图标。

![任务栏显示效果：今日消耗、近30天消耗、余额与峰谷时段](screenshots/taskbar.png)

## 安装

1. 把对应位数的 DLL 放到 TrafficMonitor 程序目录下的 `plugins` 文件夹（没有就新建）：
   - x64 版 TrafficMonitor（常见）：`DeepSeekUsage_x64.dll`
   - x86 版 TrafficMonitor：`DeepSeekUsage_x86.dll`
   - 也可以重命名为 `DeepSeekUsage.dll`，文件名不影响加载。
2. 重启 TrafficMonitor。在「选项 → 常规设置 → 插件管理」中可看到「DeepSeek 用量」。
3. 在任务栏窗口上右键 →「显示设置」，勾选「DeepSeek 今日消耗」「DeepSeek 近30天消耗」「DeepSeek 余额」。
   （也可以右键任务栏上的插件项目 →「DeepSeek 用量」子菜单里勾选项目，或使用「设置...」「立即刷新」「打开 DeepSeek 用量页面」。）

## 登录方式

### 方式一：浏览器登录 DeepSeek 账号（推荐）

1. 打开插件设置：「选项 → 常规设置 → 插件管理」选中「DeepSeek 用量」→「选项设置」（或右键任务栏项目 →「DeepSeek 用量」→「设置...」）。
2. 点击「浏览器登录 DeepSeek 账号」。
3. 默认浏览器会打开 DeepSeek 的授权页面（若浏览器里已登录 DeepSeek 账号，只需确认授权）；授权后浏览器会跳回本机 `127.0.0.1` 的回调地址并显示「登录成功」。
4. 设置窗口显示「登录成功」后点击「确定」保存，插件会立即刷新。

说明：

- 用的是和 DeepSeek Harness 桌面端相同的账号登录协议（平台 `/auth-api/v0/dsh/auth_init` → 浏览器 `/dsh/authorize` 授权 → 本机 `127.0.0.1:<随机端口>/oauth/callback` 回调 → `/auth-api/v0/dsh/auth_exchange` 换取账号 Token），全程 PKCE（S256），不需要输入密码。
- 账号 Token 以 `x-dsh-auth-token` 请求头调用平台接口，与平台网页内嵌在 DSH 中时的方式一致。
- 账号 Token **没有过期/刷新流程**，直到你在 DeepSeek 网页退出登录、改密码或服务端失效为止；失效后任务栏会保留上次数值，悬停提示会要求重新登录，点「浏览器登录 DeepSeek 账号」重新授权即可（不需要重启 TrafficMonitor）。
- 想退出登录：设置窗口中点击「退出登录」，再点「确定」保存。
- 浏览器找不到时请手动把设置窗口里的提示看完：登录线程最多等待 5 分钟，期间关闭设置窗口会取消本次登录。

### 方式二：手动填写网页 Token（userToken，可选回退）

消耗金额也可以像以前一样通过 platform.deepseek.com 网页的 `userToken` 查询（**不是** `sk-` 开头的 API Key，API Key 无法查询消耗）：

1. 用浏览器登录 <https://platform.deepseek.com/usage>，按 `F12` 打开开发者工具 → **Application（应用）** → **Local Storage** → `https://platform.deepseek.com` → 复制 `userToken` 的 value（通常以 `eyJ` 开头）。
2. 粘贴到插件设置的 Token 输入框并确定。

插件优先使用账号登录；如果账号 Token 调消耗接口被平台拒绝而你又填了 userToken，会自动回退用 userToken 查询消耗，余额仍走账号 Token。

Token 只保存在本机配置文件中：`<TrafficMonitor 配置目录>\plugins\DeepSeekUsage.ini`（便携版就是安装目录下的 `plugins\DeepSeekUsage.ini`）。该文件等同于登录态，请勿分享。

## 刷新与配置项

- 默认每 **5 分钟**刷新一次，可在设置窗口调为 1–120 分钟；每轮刷新发 2 个请求（消耗 + 余额）。
- 配置文件 `DeepSeekUsage.ini`：

  ```ini
  [DeepSeek]
  AccountToken=...     ; 浏览器登录 DeepSeek 账号得到的 Token（推荐）
  DeviceId=...         ; 登录时生成的随机设备 ID
  Token=eyJ...         ; 可选：手动填写的网页 userToken（回退用）
  IntervalMinutes=5
  Holidays=2028-01-01,2028-01-02   ; 可选：追加法定节假日日期（YYYY-MM-DD，逗号分隔）
  ```

- 刷新失败（网络异常、登录失效等）时会保留上一次的数值，并在悬停提示里显示失败原因。
- 双击任意一个插件显示项，会在浏览器中打开 DeepSeek 用量页面。

## 峰谷时段

依据 DeepSeek 官方定价页（<https://api-docs.deepseek.com/zh-cn/quick_start/pricing>）：

- **峰时（高峰时段）**：北京时间（UTC+8）周一至周五（不含中国法定节假日）09:00–12:00、14:00–18:00，按标准价计费；
- **谷时（空闲时段）**：其余所有时间，包括周末及中国法定节假日全天，价格为峰时的一半。

任务栏「时段:」项按当前时间实时显示「峰时」或「谷时」（不依赖登录状态），悬停提示里也会显示当前时段和峰时定义。节假日日期内置了国务院办公厅 2026、2027 年放假安排；其他年份可在 INI 中追加（逗号分隔，YYYY-MM-DD）：

```ini
[DeepSeek]
Holidays=2028-01-01,2028-01-02,2028-01-03
```

## 数据来源与限制

- 消耗：`GET https://platform.deepseek.com/api/v0/usage/by_api_key/cost?start&end&tz=28800` —— 返回按天分桶的消耗金额（`buckets[{time, cost}]`）。插件一次请求取「29 天前 0 点 → 今天结束」共 30 天的数据，再在本地按天拆分出今日和近 30 天。窗口上限为 31 天，30 天符合限制；时区按本机时区偏移取整到 15 分钟。
- 余额：`GET https://platform.deepseek.com/api/v0/users/get_user_summary` —— 钱包余额（`normal_wallets` 充值 + `bonus_wallets` 赠送），按币种（优先 CNY，其次 USD）求和。
- 登录：`POST /auth-api/v0/dsh/auth_init`、`POST /auth-api/v0/dsh/auth_exchange`、`POST /auth-api/v0/dsh/auth_cancel`（DeepSeek Harness 账号登录协议）。
- 以上均为 DeepSeek 网页后台 / Harness 的**非公开接口**，没有公开文档，DeepSeek 随时可能修改或下线；若返回格式变化，悬停提示会显示「无法解析用量数据（返回格式可能已变更）」或登录失败原因。

## 构建与测试

需要 Visual Studio 的 C++ 生成工具（MSVC + Windows SDK，纯 Win32，不依赖 MFC/ATL）。

```bat
build.bat          :: 生成 build\DeepSeekUsage_x64.dll 和 build\DeepSeekUsage_x86.dll
test.bat           :: 编译并运行解析/聚合单元测试
test.bat --live    :: 另外真实请求一次平台接口（不带有效凭据，预期 40003）
test.bat --auth-init :: 另外真实调用一次 auth_init（不登录，只确认平台接受请求格式）
```

## 源码结构

| 文件 | 作用 |
| --- | --- |
| `PluginInterface.h` | TrafficMonitor 官方插件接口（来自主仓库 `include/PluginInterface.h`） |
| `Plugin.h/.cpp` | `ITMPlugin` 实现、3 个显示项、后台刷新线程、配置读写、账号/手动 Token 双模式与回退 |
| `DeepSeekApi.h/.cpp` | WinHTTP 请求、用量/余额/登录响应解析、按天聚合 |
| `DeepSeekAuth.h/.cpp` | 浏览器登录 DeepSeek 账号（PKCE、SHA-256、本机 127.0.0.1 回调服务、auth_init/exchange） |
| `PeakTime.h` | 峰谷时段判定（峰时窗口 + 2026/2027 年法定节假日表） |
| `MiniJson.h` | 极简 JSON 解析器（无第三方依赖） |
| `OptionsDlg.h/.cpp` | 设置窗口（内存中构造的 Win32 对话框，含登录/退出按钮与后台登录线程） |
| `dllmain.cpp` | DLL 入口，导出 `TMPluginGetInstance` |
| `DeepSeekUsage.rc` / `resource.h` / `deepseek_logo.ico` | 插件图标资源：黑色鲸鱼 logo（由 DeepSeek 官网 favicon 改色生成多尺寸 ICO），用于右键菜单和插件管理列表的图标 |
| `build.bat` / `test.bat` / `test_api.cpp` | 构建与自测 |

## 许可证

本项目代码以 [MIT License](LICENSE) 开源。`PluginInterface.h` 来自 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 项目（GPL-3.0），仅作为插件接口声明引用；插件图标为 DeepSeek 的鲸鱼 logo（取自 DeepSeek 官网 favicon，商标归 DeepSeek 所有）。
