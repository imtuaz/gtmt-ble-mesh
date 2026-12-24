# Hệ thống, tính năng, giao thức

```
Cơ bản:  HTU21 (I2C) ┐                 ┌ LCD
        DHT22 (1 dây)┴ EFR32xG21 ─────┼ BLE quảng bá v1 (bản rõ) → app Android / Simplicity Connect
                                      └ UART → app PC (C) → SQLite → Supabase → dashboard web

Mesh:    board cảm biến ─BLE quảng bá v2 (AES-CCM, L1)→ CLIENT ─Mesh (L2) + khung L3→ [RELAY] → SERVER ─UART→ app PC → Supabase
        Provisioner: dựng mạng 1 lần, sau đó nạp lại thành board cảm biến
```

## Tính năng
**Firmware cơ bản (`sensor_basic`):** driver HTU21 (CRC-8, cấu hình thanh ghi, đo không chặn), driver DHT22 (tự đo độ rộng xung, checksum), hai cảm biến kiểm tra chéo rồi mới lọc trung bình/trung vị, LCD, °C/°F, bật/tắt từng cảm biến, chu kỳ đo 2–3600 s, chu kỳ quảng bá 100–10000 ms, lưu cấu hình và số lần khởi động vào NVM3, một cảm biến hỏng thì cái kia vẫn chạy.

**App PC:** menu
1 trạng thái · 2 xem cấu hình MCU · 3 chu kỳ đo · 4 chu kỳ quảng bá · 5 bộ lọc · 6 bật/tắt cảm biến · 7 °C/°F · 8 đo ngay · 9 xem dữ liệu local · 10 thống kê + đối chứng · 11 xem cloud · 12 thống kê giờ trên cloud · 13 kiểm tra nhất quán · 14 bật/tắt realtime · 15 trạng thái Mesh (PDR, RTT, nén) · 16 đổi N và nettx · 17 reset bộ đếm mọi node · 18 chạy lại kiểm tra chéo trên số liệu đã lưu · 0 thoát.
Với `sensor_basic`, mỗi lần đo hiện 1 dòng: số gốc, số sau lọc, con đang được dùng.
Tự kết nối lại cổng COM, gửi lại khi không có ACK, đẩy bù khi có mạng, chống trùng bằng khóa duy nhất.

**Supabase:** bảng `measurements`, `config_events`, view `stats_hourly`, RLS chỉ cho tài khoản đăng nhập. Schema: `database/supabase_schema.sql`.

**Dashboard:** 1 file HTML; nhiệt độ, độ ẩm, độ chênh 2 cảm biến, tỉ lệ lỗi; khung 1 phút đến 7 ngày; tự làm mới từ 2 s; lọc thiết bị/cảm biến; xuất CSV; nút xem thử là dữ liệu giả.

**App Android:** quét, giải mã v1 và v2, đồ thị, RSSI, số gói lỡ, gói thô; mục Bảo mật: nhãn xanh (đúng khóa), đỏ (SAI MIC), cam (chặn phát lại); tab Định vị trong nhà theo RSSI.

**Mesh:** 1 firmware `mesh_node` cho 4 vai trò chọn bằng nút, Provisioner tự động, nén delta gộp N = 1–8 mẫu, mã hóa 3 lớp, chống phát lại, ACK đo RTT, thống kê từng node, đổi cấu hình từ PC qua Mesh.

## UART: `AA | LEN | SEQ | CMD | PAYLOAD | CRC16` (115200 8N1)
LEN tính từ SEQ đến hết PAYLOAD; CRC16-CCITT tính từ LEN đến hết PAYLOAD, gửi little-endian.

| CMD | Tên | Chiều |
|---|---|---|
| 01 / 81 | PING / PONG | PC→MCU / MCU→PC, mỗi 2 s, quá 6 s coi như mất kết nối |
| 02 / 82 | GET_CFG / CFG | đồng bộ cấu hình khi kết nối |
| 03 | SET_CFG | trả 7E ACK hoặc 7F NACK; 300 ms không có ACK thì gửi lại |
| 04 | MEASURE_NOW | đo ngay |
| 10, 11 | DATA, BOOT | MCU→PC |
| 12 | RAW | MCU→PC, số gốc của lần đo, gửi ngay trước DATA; chỉ `sensor_basic` có |
| 20, 21, 22, 23 | MESH_DATA, STATS, CTRL, INFO | Mesh, board Server ↔ PC |

## Kiểm tra chéo hai cảm biến
`crosscheck.c`, gọi trong `finish_measurement()` của `sensor_basic/app.c`, trước bộ lọc. Chỉ so nhiệt độ.

- Lệch nhau không quá 5 °C: tin cả hai, dùng HTU21, học độ lệch quen thuộc giữa hai con.
- Lệch quá 5 °C: loại con vừa nhảy xa hơn khỏi số tốt gần nhất của chính nó, trạng thái thành 7 (`SENS_MISMATCH`). Chỉ tính là nhảy khi đổi quá 2 °C, chu kỳ đo dài thì nới thêm 2 °C mỗi phút. Con này chỉ được dùng lại khi hai con khớp nhau, hoặc khi con kia mất mà số của nó đã về gần số tốt cũ.
- Lệch ngay từ đầu, không con nào nhảy: chưa biết con nào sai nên không chọn.
- HTU21 hỏng hoặc bị loại: dùng DHT22 cộng độ lệch đã học, nhiệt độ gần như không bị giật.

## Gói quảng bá
- **v1 (cơ bản)**, manufacturer data, company `FFFF`: `01 | seq | T1(2) | RH1(2) | T2(2) | RH2(2) | status`, số little-endian × 100. Ví dụ `C4 09` = 0x09C4 = 2500 = 25,00 °C.
- **Khung bảo mật v2 (L1 và L3 cùng dạng):** `hdr(1) | src(2) | ctr(4, big-endian) | ciphertext | MIC(4)`. AES-128-CCM, nonce = 7 byte đầu + `"GTMT"` + `00 00`, AAD = 7 byte đầu. `ctr = (boot << 20) | seq`.
- Tên `GTMT-xxxx` của v2 nằm trong scan response.

## Mesh
Vendor `0x1221`, model `0x2222`. Opcode: 1 DATA, 2 ACK, 3 STATS, 4 CTRL.

| Nhóm | Ai nghe |
|---|---|
| 0xC010 | Relay |
| 0xC011 | Server |
| 0xC012 (CTRL) | Client, Relay |
| 0xC013 (ACK) | Client |

Vai trò lưu NVM khóa `0x0A001`: 1 Client→Server, 2 Client→Relay, 3 Relay, 4 Server. Lúc đầu Client gửi vào nhóm 0xC011; khi nhận ACK/CTRL thì học được địa chỉ Server và chuyển sang **unicast**. Lô được gửi khi đủ N mẫu hoặc chờ quá 30 s. Bảng chống phát lại nằm trong RAM của Client.

Nút trên `mesh_node`: PB0 = chuyển, PB1 = chọn; giữ PB1 trên 1 s = đổi vai trò; giữ PB0 lúc RESET = xóa provisioning.

## Bản đồ code
| Việc | File |
|---|---|
| Vòng chính bản cơ bản | `firmware/sensor_basic/app.c` |
| Cảm biến | `firmware/sensor_basic/si7021_drv.c` (HTU21), `dht22_drv.c` |
| Kiểm tra chéo, lọc | `firmware/sensor_basic/crosscheck.c`, `filter.c`; `pc_app` có bản sao để chạy lại trên số liệu cũ |
| Giao thức UART | `gtmt_proto.h`, firmware `uart_link.c`, PC `link.c` |
| Nén, mã hóa dùng chung | `firmware/common/gtmt_codec.c`, `gtmt_crypto.c` |
| Client/Relay/Server | `firmware/mesh_node/app.c` |
| Provisioner | `firmware/mesh_provisioner/app.c` |
| Quảng bá mã hóa | `firmware/sensor_adv/ble_adv.c` |
| PC: menu / DB / cloud / Mesh | `pc_app/main.c`, `db.c`, `cloud.c`, `mesh.c` |
| App điện thoại | `mobile_app/lib/main.dart`, `scan_service.dart`, `gtmt_packet.dart`, `gtmt_crypto.dart` |
