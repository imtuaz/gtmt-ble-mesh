// main.dart - App dien thoai cho he thong GTMT (EFR32xG21).
//
// Tab "Thiet bi" (Cau 1):
//  - Quet BLE lien tuc, loc thiet bi co Manufacturer Data company 0xFFFF, version 1
//  - Giai ma nhiet do / do am cua 2 cam bien (HTU21/Si7021, DHT22)
//  - Danh gia chat luong quang ba: so goi nhan, chu ky advertising, so lan bo lo cap nhat
//  - Man hinh chi tiet: bieu do nho lich su nhiet do / do am, RSSI, goi tho (hex)
// Tab "Dinh vi" (Cau 2): xem positioning/locate_page.dart
import 'dart:async';
import 'dart:math' as math;

import 'package:flutter/material.dart';
import 'package:flutter_blue_plus/flutter_blue_plus.dart';

import 'gtmt_packet.dart';
import 'positioning/locate_page.dart';
import 'positioning/locator.dart';
import 'scan_service.dart';

const Color kSi = Color(0xFF2A78D6);   // HTU21/Si7021 - cung mau voi dashboard
const Color kDht = Color(0xFFEB6834);  // DHT22

final Locator locator = Locator(ScanService.instance);

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  ScanService.instance.init();
  locator.init();
  runApp(const GtmtApp());
}

class GtmtApp extends StatelessWidget {
  const GtmtApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'GTMT Scanner',
      debugShowCheckedModeBanner: false,
      theme: ThemeData(colorSchemeSeed: kSi, useMaterial3: true),
      darkTheme: ThemeData(colorSchemeSeed: kSi, useMaterial3: true, brightness: Brightness.dark),
      home: const HomeShell(),
    );
  }
}

class HomeShell extends StatefulWidget {
  const HomeShell({super.key});

  @override
  State<HomeShell> createState() => _HomeShellState();
}

class _HomeShellState extends State<HomeShell> {
  int _tab = 0;

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      body: IndexedStack(index: _tab, children: [
        const ScanPage(),
        LocatePage(loc: locator),
      ]),
      bottomNavigationBar: NavigationBar(
        selectedIndex: _tab,
        onDestinationSelected: (i) => setState(() => _tab = i),
        destinations: const [
          NavigationDestination(icon: Icon(Icons.sensors), label: 'Thiết bị'),
          NavigationDestination(icon: Icon(Icons.my_location), label: 'Định vị'),
        ],
      ),
    );
  }
}

/* ======================= Man hinh quet ======================= */

class ScanPage extends StatefulWidget {
  const ScanPage({super.key});

  @override
  State<ScanPage> createState() => _ScanPageState();
}

class _ScanPageState extends State<ScanPage> {
  final ScanService svc = ScanService.instance;
  bool _onlyGtmt = true;

  @override
  Widget build(BuildContext context) {
    return AnimatedBuilder(animation: svc, builder: (context, _) => _build(context));
  }

  Widget _build(BuildContext context) {
    final devices = svc.devices;
    final list = devices.values.where((d) => !_onlyGtmt || d.isGtmt).toList()
      ..sort((a, b) {
        if (a.isGtmt != b.isGtmt) return a.isGtmt ? -1 : 1;
        return b.rssi.compareTo(a.rssi);
      });
    final cs = Theme.of(context).colorScheme;

    return Scaffold(
      appBar: AppBar(
        title: const Text('GTMT Scanner'),
        actions: [
          Row(children: [
            const Text('Chỉ GTMT'),
            Switch(value: _onlyGtmt, onChanged: (v) => setState(() => _onlyGtmt = v)),
          ]),
          IconButton(
            tooltip: 'Xóa danh sách',
            icon: const Icon(Icons.delete_sweep_outlined),
            onPressed: svc.clear,
          ),
        ],
      ),
      body: Column(children: [
        if (svc.adapter != BluetoothAdapterState.on)
          _banner(cs.errorContainer, cs.onErrorContainer, Icons.bluetooth_disabled,
              'Bluetooth đang tắt. Hãy bật Bluetooth (và Vị trí trên Android 11 trở xuống).'),
        if (svc.error != null)
          _banner(cs.errorContainer, cs.onErrorContainer, Icons.error_outline, svc.error!),
        Padding(
          padding: const EdgeInsets.fromLTRB(16, 8, 16, 0),
          child: Row(children: [
            Icon(svc.scanning ? Icons.radar : Icons.pause_circle_outline, size: 18, color: cs.primary),
            const SizedBox(width: 6),
            Text(svc.scanning ? 'Đang quét…' : 'Đã dừng quét'),
            const Spacer(),
            Text('${devices.values.where((d) => d.isGtmt).length} thiết bị GTMT · ${devices.length} tổng',
                style: Theme.of(context).textTheme.bodySmall),
          ]),
        ),
        Expanded(
          child: list.isEmpty
              ? const Center(child: Text('Chưa thấy thiết bị nào.\nĐưa điện thoại lại gần kit.',
                  textAlign: TextAlign.center))
              : ListView.builder(
                  padding: const EdgeInsets.all(12),
                  itemCount: list.length,
                  itemBuilder: (_, i) => list[i].isGtmt
                      ? _GtmtCard(d: list[i], onTap: () => _openDetail(list[i]))
                      : _OtherTile(d: list[i]),
                ),
        ),
      ]),
      floatingActionButton: FloatingActionButton.extended(
        onPressed: svc.adapter == BluetoothAdapterState.on ? svc.toggle : null,
        icon: Icon(svc.scanning ? Icons.stop : Icons.play_arrow),
        label: Text(svc.scanning ? 'Dừng' : 'Quét'),
      ),
    );
  }

  Widget _banner(Color bg, Color fg, IconData icon, String text) => Container(
        width: double.infinity,
        color: bg,
        padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 10),
        child: Row(children: [
          Icon(icon, color: fg, size: 18),
          const SizedBox(width: 8),
          Expanded(child: Text(text, style: TextStyle(color: fg))),
        ]),
      );

  void _openDetail(DeviceTrack d) {
    Navigator.of(context).push(MaterialPageRoute(builder: (_) => DetailPage(track: d)));
  }
}

String _fmt(double? v, [int digits = 1]) => v == null ? '—' : v.toStringAsFixed(digits);

String _ago(DateTime t) {
  final s = DateTime.now().difference(t).inSeconds;
  if (s < 2) return 'vừa xong';
  if (s < 60) return '$s giây trước';
  return '${s ~/ 60} phút trước';
}

class _GtmtCard extends StatelessWidget {
  final DeviceTrack d;
  final VoidCallback onTap;
  const _GtmtCard({required this.d, required this.onTap});

  @override
  Widget build(BuildContext context) {
    final p = d.packet!;
    final tt = Theme.of(context).textTheme;
    final stale = DateTime.now().difference(d.lastSeen).inSeconds > 10;
    return Card(
      margin: const EdgeInsets.only(bottom: 12),
      child: InkWell(
        borderRadius: BorderRadius.circular(12),
        onTap: onTap,
        child: Padding(
          padding: const EdgeInsets.all(14),
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            Row(children: [
              Icon(Icons.thermostat, color: Theme.of(context).colorScheme.primary),
              const SizedBox(width: 6),
              Expanded(
                child: Text(d.name.isEmpty ? '(không tên)' : d.name,
                    style: tt.titleMedium?.copyWith(fontWeight: FontWeight.w600)),
              ),
              _RssiBadge(rssi: d.rssi),
            ]),
            Text(d.id, style: tt.bodySmall),
            const SizedBox(height: 6),
            _SecChip(d: d),
            const SizedBox(height: 10),
            if (p.sec == SecState.badMic)
              _BadMicBox(d: d)
            else
              Row(children: [
                Expanded(child: _SensorBox(label: 'HTU21/Si7021 · I²C', color: kSi, v: p.si)),
                const SizedBox(width: 10),
                Expanded(child: _SensorBox(label: 'DHT22 · 1-Wire', color: kDht, v: p.dht)),
              ]),
            const SizedBox(height: 10),
            DefaultTextStyle(
              style: tt.bodySmall!,
              child: Wrap(spacing: 14, runSpacing: 4, children: [
                Text(p.secure ? 'boot ${p.boot} · lần đo ${p.measSeq}' : 'seq ${p.seq}'),
                Text('${d.packets} gói'),
                Text('chu kỳ ~${d.avgGapMs == null ? '—' : '${d.avgGapMs!.round()} ms'}'),
                Text('lỡ ${d.missed} cập nhật'),
                Text(stale ? '⚠ mất tín hiệu ${_ago(d.lastSeen)}' : _ago(d.lastSeen)),
              ]),
            ),
          ]),
        ),
      ),
    );
  }
}

/// Nhan trang thai bao mat: Ban ro (v1) / AES-CCM OK / Sai MIC / Phat lai
class _SecChip extends StatelessWidget {
  final DeviceTrack d;
  const _SecChip({required this.d});

  @override
  Widget build(BuildContext context) {
    final p = d.packet!;
    final cs = Theme.of(context).colorScheme;
    final recent = d.lastSecTime != null && DateTime.now().difference(d.lastSecTime!).inSeconds < 10;
    late final IconData icon;
    late final String text;
    late final Color color;
    if (!p.secure) {
      icon = Icons.lock_open;
      text = 'Bản rõ (v1) · không mã hóa';
      color = cs.outline;
    } else if (p.sec == SecState.badMic) {
      icon = Icons.gpp_bad;
      text = 'SAI MIC · không giải mã được';
      color = cs.error;
    } else if (recent && d.replay > 0 && (d.lastSecEvent ?? '').startsWith('Phát')) {
      icon = Icons.replay;
      text = 'Chặn gói PHÁT LẠI';
      color = Colors.orange.shade800;
    } else {
      icon = Icons.lock;
      text = 'AES-128-CCM · MIC đúng';
      color = Colors.green.shade700;
    }
    final extra = <String>[
      if (d.micFail > 0) 'sai MIC ${d.micFail}',
      if (d.replay > 0) 'phát lại ${d.replay}',
    ];
    return Wrap(spacing: 8, crossAxisAlignment: WrapCrossAlignment.center, children: [
      Container(
        padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
        decoration: BoxDecoration(
          border: Border.all(color: color),
          borderRadius: BorderRadius.circular(20),
        ),
        child: Row(mainAxisSize: MainAxisSize.min, children: [
          Icon(icon, size: 15, color: color),
          const SizedBox(width: 4),
          Text(text, style: TextStyle(color: color, fontWeight: FontWeight.w600, fontSize: 12)),
        ]),
      ),
      if (extra.isNotEmpty)
        Text('Đã chặn: ${extra.join(' · ')}', style: Theme.of(context).textTheme.bodySmall),
    ]);
  }
}

class _BadMicBox extends StatelessWidget {
  final DeviceTrack d;
  const _BadMicBox({required this.d});

  @override
  Widget build(BuildContext context) {
    final cs = Theme.of(context).colorScheme;
    return Container(
      width: double.infinity,
      padding: const EdgeInsets.all(10),
      decoration: BoxDecoration(
        color: cs.errorContainer,
        borderRadius: BorderRadius.circular(10),
      ),
      child: Text(
        'Gói mã hóa không đúng khóa L1 hoặc đã bị sửa → app loại bỏ, '
        'không hiển thị dữ liệu.\nĐã nhận ${d.micFail} gói sai MIC.',
        style: TextStyle(color: cs.onErrorContainer),
      ),
    );
  }
}

class _SensorBox extends StatelessWidget {
  final String label;
  final Color color;
  final SensorValue v;
  const _SensorBox({required this.label, required this.color, required this.v});

  @override
  Widget build(BuildContext context) {
    final tt = Theme.of(context).textTheme;
    return Container(
      padding: const EdgeInsets.all(10),
      decoration: BoxDecoration(
        border: Border.all(color: Theme.of(context).dividerColor),
        borderRadius: BorderRadius.circular(10),
      ),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Row(children: [
          Container(width: 9, height: 9, decoration: BoxDecoration(color: color, borderRadius: BorderRadius.circular(2))),
          const SizedBox(width: 5),
          Flexible(child: Text(label, style: tt.labelMedium, overflow: TextOverflow.ellipsis)),
        ]),
        const SizedBox(height: 4),
        if (v.valid) ...[
          Text('${_fmt(v.temp, 2)} °C', style: tt.titleLarge?.copyWith(fontWeight: FontWeight.w600)),
          Text('${_fmt(v.rh, 2)} %RH', style: tt.bodyMedium),
        ] else ...[
          Text('LỖI / TẮT', style: tt.titleMedium?.copyWith(color: Theme.of(context).colorScheme.error)),
          Text('cảm biến không hợp lệ', style: tt.bodySmall),
        ],
      ]),
    );
  }
}

class _RssiBadge extends StatelessWidget {
  final int rssi;
  const _RssiBadge({required this.rssi});

  @override
  Widget build(BuildContext context) {
    final bars = rssi >= -60 ? 3 : rssi >= -75 ? 2 : rssi >= -90 ? 1 : 0;
    return Row(mainAxisSize: MainAxisSize.min, children: [
      Icon([Icons.signal_cellular_0_bar, Icons.signal_cellular_alt_1_bar,
            Icons.signal_cellular_alt_2_bar, Icons.signal_cellular_alt][bars], size: 18),
      const SizedBox(width: 3),
      Text('$rssi dBm', style: Theme.of(context).textTheme.bodySmall),
    ]);
  }
}

class _OtherTile extends StatelessWidget {
  final DeviceTrack d;
  const _OtherTile({required this.d});

  @override
  Widget build(BuildContext context) => ListTile(
        dense: true,
        leading: const Icon(Icons.bluetooth),
        title: Text(d.name.isEmpty ? '(không tên)' : d.name),
        subtitle: Text(d.id),
        trailing: Text('${d.rssi} dBm'),
      );
}

/* ======================= Man hinh chi tiet ======================= */

class DetailPage extends StatefulWidget {
  final DeviceTrack track;
  const DetailPage({super.key, required this.track});

  @override
  State<DetailPage> createState() => _DetailPageState();
}

class _DetailPageState extends State<DetailPage> {
  Timer? _t;

  @override
  void initState() {
    super.initState();
    _t = Timer.periodic(const Duration(seconds: 1), (_) => setState(() {}));
  }

  @override
  void dispose() {
    _t?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final d = widget.track;
    final p = d.packet!;
    final tt = Theme.of(context).textTheme;
    final h = d.history;
    List<double?> pick(double? Function(GtmtPacket) f) => h.map((s) => f(s.p)).toList();

    return Scaffold(
      appBar: AppBar(title: Text(d.name.isEmpty ? d.id : d.name)),
      body: ListView(padding: const EdgeInsets.all(16), children: [
        Row(children: [
          Expanded(child: _SensorBox(label: 'HTU21/Si7021 · I²C', color: kSi, v: p.si)),
          const SizedBox(width: 10),
          Expanded(child: _SensorBox(label: 'DHT22 · 1-Wire', color: kDht, v: p.dht)),
        ]),
        const SizedBox(height: 18),
        Text('Nhiệt độ (°C) – ${h.length} lần cập nhật gần nhất', style: tt.titleSmall),
        const SizedBox(height: 6),
        _Spark(series: [pick((x) => x.si.temp), pick((x) => x.dht.temp)], colors: const [kSi, kDht]),
        const SizedBox(height: 16),
        Text('Độ ẩm (%RH)', style: tt.titleSmall),
        const SizedBox(height: 6),
        _Spark(series: [pick((x) => x.si.rh), pick((x) => x.dht.rh)], colors: const [kSi, kDht]),
        const SizedBox(height: 8),
        const Row(children: [
          _Legend(color: kSi, text: 'HTU21/Si7021'),
          SizedBox(width: 16),
          _Legend(color: kDht, text: 'DHT22'),
        ]),
        const SizedBox(height: 16),
        Text('RSSI (dBm)', style: tt.titleSmall),
        const SizedBox(height: 6),
        _Spark(series: [d.rssiHistory.map((e) => e.toDouble()).toList()],
            colors: [Theme.of(context).colorScheme.outline], height: 70),
        const SizedBox(height: 18),
        Text('Chất lượng quảng bá', style: tt.titleSmall),
        const SizedBox(height: 6),
        _kv('Số gói nhận được', '${d.packets}'),
        _kv('Số lần dữ liệu mới (seq đổi)', '${d.updates}'),
        _kv('Cập nhật bị bỏ lỡ', '${d.missed}'),
        _kv('Khoảng cách TB giữa 2 gói', d.avgGapMs == null ? '—' : '${d.avgGapMs!.round()} ms'),
        _kv('RSSI hiện tại', '${d.rssi} dBm'),
        _kv('Nhận gói cuối', _ago(d.lastSeen)),
        if (p.secure) ...[
          const SizedBox(height: 18),
          Text('Bảo mật (lớp L1 · AES-128-CCM)', style: tt.titleSmall),
          const SizedBox(height: 6),
          _kv('Trạng thái gói cuối', p.sec == SecState.ok ? 'MIC đúng ✓' : 'SAI MIC ✗'),
          _kv('Nguồn (src)', '0x${p.srcHex}'),
          _kv('Bộ đếm ctr', '${p.ctr} (boot ${p.boot}, lần đo ${p.measSeq})'),
          _kv('Gói sai MIC đã loại', '${d.micFail}'),
          _kv('Gói phát lại đã chặn', '${d.replay}'),
          if (d.lastSecEvent != null) _kv('Cảnh báo gần nhất', '${d.lastSecEvent} · ${_ago(d.lastSecTime!)}'),
        ],
        const SizedBox(height: 12),
        Text('Gói thô (Manufacturer Data)', style: tt.titleSmall),
        const SizedBox(height: 4),
        SelectableText(p.hex, style: const TextStyle(fontFamily: 'monospace')),
        const SizedBox(height: 4),
        if (!p.secure)
          Text('company | ver | seq | T_si | RH_si | T_dht | RH_dht | status  (little-endian, ×100)',
              style: tt.bodySmall)
        else ...[
          Text('company | ver=2 | hdr | src | ctr | ciphertext (9) | MIC (4)', style: tt.bodySmall),
          const SizedBox(height: 10),
          Text('Bản rõ sau giải mã', style: tt.titleSmall),
          const SizedBox(height: 4),
          SelectableText(p.plain == null ? '— (sai MIC, không giải mã)' : GtmtPacket.hexOf(p.plain!),
              style: const TextStyle(fontFamily: 'monospace')),
          const SizedBox(height: 4),
          Text('T_htu | RH_htu | T_dht | RH_dht | status  (little-endian, ×100)', style: tt.bodySmall),
        ],
      ]),
    );
  }

  Widget _kv(String k, String v) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 3),
        child: Row(children: [Expanded(child: Text(k)), Text(v, style: const TextStyle(fontWeight: FontWeight.w600))]),
      );
}

class _Legend extends StatelessWidget {
  final Color color;
  final String text;
  const _Legend({required this.color, required this.text});

  @override
  Widget build(BuildContext context) => Row(mainAxisSize: MainAxisSize.min, children: [
        Container(width: 10, height: 10, decoration: BoxDecoration(color: color, borderRadius: BorderRadius.circular(2))),
        const SizedBox(width: 6),
        Text(text),
      ]);
}

/// Bieu do duong nho, tu ve bang CustomPainter (khong can thu vien ngoai)
class _Spark extends StatelessWidget {
  final List<List<double?>> series;
  final List<Color> colors;
  final double height;
  const _Spark({required this.series, required this.colors, this.height = 120});

  @override
  Widget build(BuildContext context) {
    final cs = Theme.of(context).colorScheme;
    return SizedBox(
      height: height,
      width: double.infinity,
      child: CustomPaint(
        painter: _SparkPainter(series, colors, cs.outlineVariant, cs.onSurfaceVariant),
      ),
    );
  }
}

class _SparkPainter extends CustomPainter {
  final List<List<double?>> series;
  final List<Color> colors;
  final Color grid;
  final Color text;
  _SparkPainter(this.series, this.colors, this.grid, this.text);

  @override
  void paint(Canvas canvas, Size size) {
    final vals = series.expand((s) => s).whereType<double>().toList();
    const left = 40.0;
    final w = size.width - left, h = size.height - 6;
    final gp = Paint()
      ..color = grid
      ..strokeWidth = 1;
    if (vals.isEmpty) {
      canvas.drawLine(Offset(left, h), Offset(size.width, h), gp);
      return;
    }
    var lo = vals.reduce(math.min), hi = vals.reduce(math.max);
    if (hi - lo < 0.5) {
      final mid = (hi + lo) / 2;
      lo = mid - 0.25;
      hi = mid + 0.25;
    }
    final pad = (hi - lo) * 0.1;
    lo -= pad;
    hi += pad;

    // luoi + nhan truc y (3 muc)
    for (var i = 0; i <= 2; i++) {
      final v = lo + (hi - lo) * i / 2;
      final y = 3 + h - (v - lo) / (hi - lo) * h;
      canvas.drawLine(Offset(left, y), Offset(size.width, y), gp);
      final tp = TextPainter(
        text: TextSpan(text: v.toStringAsFixed(1), style: TextStyle(color: text, fontSize: 10)),
        textDirection: TextDirection.ltr,
      )..layout();
      tp.paint(canvas, Offset(left - tp.width - 6, y - tp.height / 2));
    }

    for (var s = 0; s < series.length; s++) {
      final data = series[s];
      if (data.isEmpty) continue;
      final paint = Paint()
        ..color = colors[s % colors.length]
        ..strokeWidth = 2
        ..style = PaintingStyle.stroke
        ..strokeCap = StrokeCap.round
        ..strokeJoin = StrokeJoin.round;
      final path = Path();
      var pen = false;
      for (var i = 0; i < data.length; i++) {
        final v = data[i];
        if (v == null) {
          pen = false; // ngat duong o cho du lieu loi
          continue;
        }
        final x = left + (data.length == 1 ? w : w * i / (data.length - 1));
        final y = 3 + h - (v - lo) / (hi - lo) * h;
        if (pen) {
          path.lineTo(x, y);
        } else {
          path.moveTo(x, y);
          pen = true;
        }
      }
      canvas.drawPath(path, paint);
    }
  }

  @override
  bool shouldRepaint(covariant _SparkPainter old) => true;
}
