# Security Policy

**English** | [简体中文](SECURITY.zh.md)

## Security Architecture & Known Protocol Boundaries

### 1. XDR-GTK TCP (`:7373`) & Embedded HTTP Web UI (`:80`) Have No Built-In TLS
- The `xdrd`-compatible XDR-GTK TCP server (`:7373`) runs over **plaintext TCP** with a **SHA-1 challenge-response (`salt + password`)** handshake. It does **not** encrypt control commands, tuning telemetry, or RDS metadata on the wire.
- The embedded ESP-IDF HTTP server (`:80`) serves the Web UI and REST API over **plaintext HTTP** (session-authenticated for admin actions).
- **Strong Recommendation**: Never expose ports `7373` or `80` directly to the public Internet (no router port forwarding / DMZ). Use this firmware strictly on a trusted local network or USB connection. For remote access, always wrap traffic inside an encrypted tunnel such as **Tailscale**, **WireGuard / VPN**, or **SSH local port forwarding** (`ssh -L 7373:<device-ip>:7373 user@lan-host`).

### 2. NVS Credentials & Factory Default Passwords
- Wi-Fi STA credentials, Web Admin credentials, and optional XDR TCP passwords are stored in the ESP32/ESP32-S3 **NVS flash partition**. On unencrypted flash chips, anyone with physical UART/flash-dump access can extract NVS contents.
- **Change the default password immediately**: The firmware ships with a placeholder Web Admin password (`tef6686`, `CONFIG_WEB_ADMIN_DEFAULT_PASSWORD`) and an open SoftAP fallback (`CONFIG_WIFI_AP_PASSWORD=""`) for first-time provisioning. Change the Web Admin password and configure a strong XDR TCP password (if enabling remote TCP control) before connecting to any shared LAN.
- Do not commit personal Wi-Fi SSIDs, passwords, LAN IPs, or private keys into `sdkconfig*`, `boards/`, or docs.

### 3. Firmware Integrity & OTA / Flashing
- When downloading prebuilt firmware packages from GitHub Releases, always verify `SHA256SUMS.txt` before flashing (`shasum -a 256 -c SHA256SUMS.txt --ignore-missing`).
- Only upload firmware binaries you built yourself or verified from an official release tag.

### 4. Compliance Boundary (RX-Only)
- `tef6686-esp32-idf` is strictly **receive-only (RX-Only)** firmware for NXP TEF6686 broadcast receivers (TEF6687/6688/6689 untested on hardware) with zero RF transmission capability.

---

## Reporting a Vulnerability

Please **do not** report security vulnerabilities in public GitHub Issues.

Use **GitHub Security Advisories** for private, coordinated disclosure:
- [Open a private security advisory](https://github.com/wwek/tef6686-esp32-idf/security/advisories/new)

Include the affected board target (`headless_esp32s3`, `pe5pvb_esp32_ili9341`, `dp666`, etc.), firmware commit/version, reproduction steps, and potential impact. We will acknowledge receipt and coordinate a fix before public disclosure.
