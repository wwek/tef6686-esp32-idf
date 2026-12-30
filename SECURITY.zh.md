# 安全策略

[English](SECURITY.md) | **简体中文**

## 安全架构与已知协议边界

### 1. XDR-GTK TCP（`:7373`）与内嵌 HTTP Web UI（`:80`）均无内置 TLS 加密
- 兼容 `xdrd` 的 XDR-GTK TCP 服务（`:7373`）运行在 **明文 TCP** 之上，仅使用 **SHA-1 挑战-应答（`salt + password`）** 鉴权，**不会加密** 链路上的控制指令、调谐遥测或 RDS 元数据。
- 内嵌 ESP-IDF HTTP 服务（`:80`）以 **明文 HTTP** 提供 Web 控制台与 REST API（管理操作受会话登录保护）。
- **强烈建议**：**切勿** 将 `7373` 或 `80` 端口直接暴露到公网（禁止路由器端口映射 / DMZ）。默认仅限本地 USB 或可信局域网使用；如需远程访问，请务必套用加密隧道，例如 **Tailscale**、**WireGuard / VPN** 或 **SSH 本地端口转发**（`ssh -L 7373:<设备局域网IP>:7373 user@lan-host`）。

### 2. NVS 凭据存储与首次上电改密建议
- Wi-Fi STA 凭据、Web 管理密码以及可选的 XDR TCP 密码持久化保存在 ESP32 / ESP32-S3 的 **NVS Flash 分区**。在未启用 Flash 加密的开发板上，具备物理串口或读取 Flash 权限的人员可读取 NVS 数据。
- **请第一时间修改默认密码**：固件出厂自带占位 Web 管理密码（`tef6686`，见 `CONFIG_WEB_ADMIN_DEFAULT_PASSWORD`）及无密码配网 SoftAP（`CONFIG_WIFI_AP_PASSWORD=""`）。接入任何共享局域网前，请立即在 Web UI **系统 -> 安全** 中修改默认管理密码，并在开启 XDR TCP 远程控制时设置高强度独立密码。
- 切勿向 `sdkconfig*`、`boards/` 或文档提交个人真实 Wi-Fi SSID/密码、私网地址或私钥。

### 3. 固件完整性与烧录校验
- 从 GitHub Releases 下载预编译固件包后，烧录前请务必通过 `SHA256SUMS.txt` 校验完整性（`shasum -a 256 -c SHA256SUMS.txt --ignore-missing`）。
- 仅刷写自行编译或来自官方 Release Tag 并通过哈希校验的固件文件。

### 4. 合规边界（纯接收 RX-Only）
- `tef6686-esp32-idf` 严格定位为面向 NXP TEF6686 广播接收芯片（TEF6687/6688/6689 理论兼容但未经实板验证）的 **纯接收（RX-Only）** 固件，不具备任何射频发射能力。

---

## 安全漏洞报告流程

请 **不要** 在公开 GitHub Issue 中披露安全漏洞细节。

请通过 **GitHub Security Advisories** 进行私密、负责任的漏洞报告：
- [提交私密安全通告](https://github.com/wwek/tef6686-esp32-idf/security/advisories/new)

报告时请尽量提供受影响的板级目标（如 `headless_esp32s3`、`pe5pvb_esp32_ili9341`、`dp666`）、固件 commit/版本号、复现步骤与潜在影响。我们将在确认后尽快协调修复，并在修复就绪后再进行公开披露。
