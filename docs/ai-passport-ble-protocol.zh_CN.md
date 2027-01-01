<p align="right">
  <strong>简体中文</strong> · <a href="ai-passport-ble-protocol.md">English</a>
</p>

# AI Passport BLE 语音协议

协议 V1 使用一个 Bluetooth Low Energy GATT 服务。AI Passport 作为外围设备，Vokie 或其他兼容应用作为中心设备。

## 服务

| 项目 | UUID | 方向 | 属性 |
| --- | --- | --- | --- |
| 语音服务 | `7f0e0001-6a7b-4b6f-9d1a-564f4b494500` | 无 | 无 |
| Control | `7f0e0002-6a7b-4b6f-9d1a-564f4b494500` | 双向 | 有响应写、通知 |
| Audio | `7f0e0003-6a7b-4b6f-9d1a-564f4b494500` | 设备到主机 | 通知 |
| Device info | `7f0e0004-6a7b-4b6f-9d1a-564f4b494500` | 设备到主机 | 读取 |

设备以 `Vokie Passport` 名称广播，只允许一个连接。主机必须协商 `ATT_MTU >= 185`，订阅 Control 和 Audio，接收并校验 `hello`，然后发送 `host_ready`。握手完成前，固件会忽略 PTT 输入。

Control 只接受有响应写。无响应写和读取 Control 不属于 V1 契约；读取 `hello` 应使用 Device info。

## 控制消息

Control 值是带 `v: 1` 的完整 UTF-8 JSON 对象，最长 182 字节。设备到主机的消息如下：

```json
{"v":1,"type":"hello","device":"ai-passport","fw":"0.1.0","codec":"ima-adpcm","sampleRate":16000,"channels":1,"frameMs":20}
{"v":1,"type":"ptt_down","sessionId":123,"seq":0}
{"v":1,"type":"ptt_up","sessionId":123,"seq":1,"finalSequence":7}
{"v":1,"type":"button_event","button":"down","event":"click","durationMs":0,"seq":2}
{"v":1,"type":"button_event","button":"ok","event":"long","durationMs":650,"seq":3}
{"v":1,"type":"device_error","sessionId":123,"message":"transport"}
```

- `sessionId` 和 `seq` 是无符号 32 位整数。
- 每次 PTT 会话的音频序号从零开始，与控制事件 `seq` 相互独立。
- 没有音频帧时使用 `finalSequence: 4294967295`。
- `device_error.message` 仅用于诊断，不能包含音频或转写内容。
- 当前设备错误包括 `audio_read`、`mtu` 和 `transport`。

主机到设备的消息如下：

```json
{"v":1,"type":"host_ready"}
{"v":1,"type":"host_state","state":"processing"}
```

固件接受 `ready`、`recording`、`processing`、`success` 和 `error`。Vokie 插件通常发送 `ready`、`processing`、`success` 或 `error`。可选的 message 字段仅用于诊断，不能包含转写文本。

## 按键语义

`button_event` 表示非 PTT 动作。当前 Vokie 主机映射如下：

| 设备动作 | 主机行为 |
| --- | --- |
| 空闲时按下 `UP` | 按下即开始采集并发送 `ptt_down`；不足 650 ms 松开保持单击切换的连续采集 |
| 采集中单击 `UP` | 松开时完成当前帧并发送 `ptt_up` |
| 空闲时长按 `UP` | 按下即开始采集，按满 650 ms 后松开完成当前帧并发送 `ptt_up` |
| 单击 `DOWN` | `send_enter` |
| 长按 `DOWN` | 切换设备本地自动发送开关（不发送主机事件） |
| 请求进行时单击 `OK` | `session_cancel` |
| 空闲时单击 `OK` | `delete_char` |
| 请求进行时长按 `OK` | `session_cancel` |
| 空闲时长按 `OK` | `clear_input` |

主机从采集开始直到收到终态 `session_state` 前，都把请求视为活动状态；该窗口覆盖 ASR、后处理、回传和粘贴。固件在 650 ms 时识别 `OK` 长按。空闲时按下 `UP` 立即开始采集；不足 650 ms 松开保持单击切换的连续采集，按满 650 ms 后松开则完成当前帧并发送 `ptt_up`。

自动发送默认关闭，每次重启恢复为关闭。按下 `DOWN` 不足 1000 ms 松开仍是发送回车的普通单击；按住 `DOWN` 满 1000 ms 仅在设备本地切换自动发送开关，不发送 `button_event`。开启后，待处理 PTT 结果先收到 `host_state` `success`、再收到主机 `host_state` `ready` 时，固件额外发送一条 `button_event`，内容为 `button: "down"`、`event: "click"`、`durationMs: 0`；主机沿用现有 `send_enter` 映射。等待 `ready` 可避免在主机完成结果处理与粘贴前发送回车。BLE V1 字段和消息类型保持不变。

仅本机成功将 `ptt_up` 入队后才允许自动发送，每次采集最多尝试一次。`processing` 不会赋予或恢复发送资格。仅收到 `success` 不会发送，后续 `ready` 负责消费结果。`success` 前的 `ready` 会撤销资格，OK 取消、采集或传输失败、主机 `error`、取消订阅和断连也会撤销。回车通知无法入队时，屏幕显示 `Auto-send failed`，可短按 `DOWN` 手动重试。V1 的 `host_state` 不含会话 ID，主机必须在转发前过滤旧会话的结果。

OK 与 DOWN 的短按在去抖后的松手事件立即触发，不等待驱动的 180 ms 双击窗口。空闲时 `UP` 在去抖后的按下事件开始采集，松手时按持续时间区分短按和满 650 ms 的长按。设备忙碌而无法开始采集时，按下 `UP` 即提示 `Wait for result`。开启自动发送后，从收到符合条件的 `success` 到处理后续 `ready` 并尝试发送回车期间，设备保持忙碌。快速连续短按分别产生动作，Vokie 忽略驱动延后的单击和双击回调。OK 与 DOWN 分别使用独立的 650 ms 和 1000 ms 长按计时，短按后马上再长按也有效。长按后松手不再触发短按动作。在主机握手前或另一连接期间开始的按压不会发送主机按键事件。

## 音频分片封装

每个 Audio 通知包含一个完整分片。多分片帧以 `(sessionId, sequence)` 为键：

| 偏移 | 大小 | 值 |
| ---: | ---: | --- |
| 0 | 2 | 魔数 `0x5041`，小端（`41 50`） |
| 2 | 1 | 封装版本 `1` |
| 3 | 1 | 保留，必须为零 |
| 4 | 4 | 会话 ID，小端 |
| 8 | 4 | 音频序号，小端 |
| 12 | 1 | 分片索引 |
| 13 | 1 | 分片数量 |
| 14 | 2 | 载荷长度，小端 |
| 16 | 可变 | ADPCM 载荷 |

载荷长度必须与通知长度一致。发送方按照协商后的 `ATT_MTU - 3 - 16` 载荷空间分片。主机必须支持最多 64 个分片、忽略重复分片，并允许乱序到达。MTU 为 185 时，一个 166 字节 ADPCM 帧正好放入一条通知。

Control 通知不进行第二层分片，每条通知必须包含一个完整 JSON 值。

## IMA ADPCM 帧

每个独立的 20 ms 帧表示 320 个 16 kHz、16-bit、单声道 PCM 采样点。编码载荷固定为 166 字节：

| 偏移 | 大小 | 值 |
| ---: | ---: | --- |
| 0 | 2 | 初始预测值，有符号 int16 小端，即采样点 0 |
| 2 | 1 | IMA 步长索引，`0..88` |
| 3 | 2 | 采样点数，无符号小端，当前为 `320` |
| 5 | 1 | 保留，必须为零 |
| 6 | 160 | 319 个低半字节优先的 IMA ADPCM 半字节及一个零填充半字节 |

解码器把预测值限制在 int16 范围，并把步长索引限制在 `0..88`。最后一个高半字节是填充，应根据 `sampleCount` 忽略。

## 生命周期与丢包处理

1. 主机连接设备、校验 MTU，并订阅 Control 和 Audio。
2. 设备发送 `hello`；主机校验后发送幂等的 `host_ready`。
3. 用户按下或单击 `UP`；设备发送 `ptt_down` 并开始采集。
4. 设备按递增序号发送音频帧。
5. 用户再次单击 `UP`；设备完成当前帧，发送带最终序号或空会话标记的 `ptt_up`。
6. 主机等待并解码 `finalSequence` 之前的完整帧，再发送主机录音会话停止命令。
7. 兼容主机可以用 320 个静音采样点替代缺失帧，但恢复数量必须有上限。Vokie 插件最多恢复 100 个缺失帧。
8. 断线或设备终止错误会取消匹配的主机请求并清空缓冲区。
9. 重新订阅后收到重复但有效的 `hello` 时，主机重新发送 `host_ready`，不改变活动会话身份。

Vokie 插件把单次会话限制为 15,000 个音频帧（五分钟），等待会话接受的时间为 1.2 秒，连续三秒没有合法音频视为停滞，并在 `ptt_up` 后最多等待 500 ms 接收已声明的尾帧。这些是主机实现限制，不是额外的 BLE 字段。

外设会请求固定 15 ms 的连接间隔、零外设延迟及 251 字节链路层发送数据长度。
中心设备可以选择其他参数；这两项请求不改变 V1 线上格式或最低 ATT MTU。
临时的本地入队失败（`ENOMEM`、`EAGAIN`、`EBUSY`）仅在音频工作任务中重试同一
音频分片，上限 80 ms；PTT 开始/结束通知的重试上限为 200 ms。该策略不重发已接受
的通知，仅在全部分片入队后递增音频序号。断连、取消订阅或替换会话会使待重试数据
失效。串口诊断记录连接间隔、MTU、订阅变化、会话帧数与重试次数，以及准确的入队
错误，不包含 PCM 或转写文本。本地入队成功不等同于主机已收到。
明确的 `host_state:error` 会取消设备采集，避免主机请求停滞后麦克风任务仍向已放弃的
会话持续发送音频。

本地采集失败发送带会话的 `device_error`，不发送可能提交残缺语音的普通 `ptt_up`。
结束事件使用工作任务的有界重试；发送失败时，仅在原会话和连接代号仍有效的情况下
请求断开该连接。正常 `ptt_up` 后，新的 UP 启动要等待主机 success/error/ready。
等待时按键只显示 "Wait for result"，不会排队稍后启动。诊断事件也会写入有界的
[设备日志](device-diagnostics.zh_CN.md)，音频空闲后才进行 Flash 读写。

## 安全与设备选择

协议 V1 不提供 BLE 配对、对端身份认证或应用层加密。CoreBluetooth 外围设备 UUID 只是路由偏好，不能证明设备身份。需要防止附近设备冒充或窃听的部署环境，应在未来协议中增加配对或应用层密码学方案。

Vokie 第一方主机目前使用 Apple Silicon Mac 上的 CoreBluetooth Helper，并可持久化首选外围设备 UUID。其他主机可以采用不同的设备选择策略，但必须保持上述线路协议不变。
