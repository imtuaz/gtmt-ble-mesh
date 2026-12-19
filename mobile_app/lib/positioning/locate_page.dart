// locate_page.dart - Man hinh dinh vi trong nha (Cau 2).
//
//  - The trang thai: dang o phong nao, toa do (lam tron theo luoi), so beacon dang dung
//  - Ban do: khu vuc, luoi, ranh gioi phong, 3 beacon, vong tron khoang cach, vi tri nguoi dung
//  - Cham vao ban do de chon "diem that" -> ghi van tay RSSI hoac do sai so
//  - Thong tin nhiet do / do am tai tung beacon
//  - Bang danh gia sai so + sao chep CSV cho bao cao
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../gtmt_packet.dart';
import 'capture_dialog.dart';
import 'loc_config.dart';
import 'loc_math.dart';
import 'loc_setup_page.dart';
import 'locator.dart';

const Color kBeacon = Color(0xFF1D9E75);
const Color kUser = Color(0xFFD85A30);
const Color kTape = Color(0xFFBA7517);

String fmtM(double v) => v.toStringAsFixed(2);
String fmtGrid(double v) => v == v.roundToDouble() ? v.toStringAsFixed(0) : v.toStringAsFixed(1);

class LocatePage extends StatefulWidget {
  final Locator loc;
  const LocatePage({super.key, required this.loc});

  @override
  State<LocatePage> createState() => _LocatePageState();
}

class _LocatePageState extends State<LocatePage> {
  Vec2? _picked; // diem that nguoi dung cham tren ban do

  Locator get loc => widget.loc;
  LocConfig get cfg => loc.cfg;

  void _openSetup() {
    Navigator.of(context).push(MaterialPageRoute(builder: (_) => LocSetupPage(loc: loc)));
  }

  void _snack(String s) => ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(s)));

  Future<void> _recordFingerprint() async {
    final p = _picked!;
    final f = await runWithCaptureDialog(context, loc, 'Ghi vân tay RSSI',
        'Đứng yên tại điểm (${fmtGrid(p.x)}, ${fmtGrid(p.y)}), cầm điện thoại ngang ngực.', () => loc.recordFingerprint(p));
    if (!mounted) return;
    _snack(f == null
        ? 'Không nhận được beacon nào, chưa ghi được.'
        : 'Đã ghi vân tay tại (${fmtGrid(p.x)}, ${fmtGrid(p.y)}) với ${f.rssi.length} beacon. Tổng ${cfg.fingerprints.length} mẫu.');
  }

  Future<void> _evaluate() async {
    final p = _picked!;
    final e = await runWithCaptureDialog(context, loc, 'Đo sai số định vị',
        'Đứng yên tại điểm (${fmtGrid(p.x)}, ${fmtGrid(p.y)}) trong 10 giây.', () => loc.evaluateAt(p));
    if (!mounted) return;
    _snack(e == null
        ? 'Chưa tính được vị trí nào trong lúc đo.'
        : 'Sai số TB ${fmtM(e.meanError)} m, đúng phòng ${(e.roomHitRate * 100).round()}%.');
  }

  @override
  Widget build(BuildContext context) {
    return AnimatedBuilder(
      animation: loc,
      builder: (context, _) {
        if (!loc.loaded) return const Center(child: CircularProgressIndicator());
        final tt = Theme.of(context).textTheme;
        final cs = Theme.of(context).colorScheme;
        final r = loc.result;
        final unassigned = cfg.beacons.where((b) => b.name.isEmpty).length;

        return Scaffold(
          appBar: AppBar(
            title: const Text('Định vị trong nhà'),
            actions: [IconButton(tooltip: 'Cài đặt định vị', icon: const Icon(Icons.tune), onPressed: _openSetup)],
          ),
          body: ListView(padding: const EdgeInsets.fromLTRB(16, 8, 16, 32), children: [
            if (unassigned > 0)
              Card(
                color: cs.tertiaryContainer,
                child: ListTile(
                  leading: Icon(Icons.info_outline, color: cs.onTertiaryContainer),
                  title: Text('Còn $unassigned beacon chưa gán thiết bị',
                      style: TextStyle(color: cs.onTertiaryContainer)),
                  subtitle: Text('Vào Cài đặt để chọn GTMT-xxxx cho từng góc.',
                      style: TextStyle(color: cs.onTertiaryContainer)),
                  trailing: FilledButton.tonal(onPressed: _openSetup, child: const Text('Cài đặt')),
                ),
              ),
            _StatusCard(result: r, cfg: cfg),
            const SizedBox(height: 10),
            SegmentedButton<LocMethod>(
              segments: const [
                ButtonSegment(value: LocMethod.trilateration, label: Text('Trilateration'), icon: Icon(Icons.change_history)),
                ButtonSegment(value: LocMethod.fingerprint, label: Text('Vân tay (KNN)'), icon: Icon(Icons.fingerprint)),
              ],
              selected: {cfg.method},
              onSelectionChanged: (s) {
                cfg.method = s.first;
                loc.save();
                if (cfg.method == LocMethod.fingerprint && cfg.fingerprints.length < 3) {
                  _snack('Cần ghi vân tay ở ít nhất vài điểm: chạm vào bản đồ rồi bấm "Ghi vân tay".');
                }
              },
            ),
            const SizedBox(height: 12),
            LayoutBuilder(builder: (context, c) {
              final w = c.maxWidth;
              final h = w * cfg.height / cfg.width;
              return GestureDetector(
                key: const ValueKey('loc-map'),
                onTapUp: (d) {
                  final p = _MapPainter.toWorld(d.localPosition, Size(w, h), cfg);
                  setState(() => _picked = snapToGrid(clampTo(p, cfg.width, cfg.height), cfg.gridStep));
                },
                child: CustomPaint(
                  size: Size(w, h),
                  painter: _MapPainter(
                    cfg: cfg,
                    loc: loc,
                    picked: _picked,
                    fg: cs.onSurface,
                    grid: cs.outlineVariant,
                  ),
                ),
              );
            }),
            const SizedBox(height: 6),
            Text('Chạm vào bản đồ để chọn điểm đứng thật (dùng để ghi vân tay hoặc đo sai số).',
                style: tt.bodySmall),
            if (_picked != null) ...[
              const SizedBox(height: 8),
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(12),
                  child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                    Row(children: [
                      const Icon(Icons.place_outlined, size: 18),
                      const SizedBox(width: 6),
                      Expanded(
                        child: Text(
                            'Điểm chọn (${fmtGrid(_picked!.x)}, ${fmtGrid(_picked!.y)}) · ${roomAt(cfg.rooms, _picked!)?.name ?? ''}',
                            style: tt.titleSmall),
                      ),
                      IconButton(
                          tooltip: 'Bỏ chọn',
                          icon: const Icon(Icons.close),
                          onPressed: () => setState(() => _picked = null)),
                    ]),
                    const SizedBox(height: 6),
                    Wrap(spacing: 8, runSpacing: 8, children: [
                      FilledButton.tonalIcon(
                        onPressed: loc.capturing ? null : _recordFingerprint,
                        icon: const Icon(Icons.fingerprint),
                        label: const Text('Ghi vân tay (6 s)'),
                      ),
                      FilledButton.icon(
                        onPressed: loc.capturing ? null : _evaluate,
                        icon: const Icon(Icons.straighten),
                        label: const Text('Đo sai số (10 s)'),
                      ),
                    ]),
                  ]),
                ),
              ),
            ],
            const SizedBox(height: 16),
            Text('Beacon và dữ liệu môi trường', style: tt.titleMedium),
            const SizedBox(height: 6),
            for (var i = 0; i < cfg.beacons.length; i++) _BeaconTile(index: i, b: cfg.beacons[i], loc: loc),
            const SizedBox(height: 16),
            _EvalSection(loc: loc, onSnack: _snack),
          ]),
        );
      },
    );
  }
}

/* ---------------------------------------------------------------- */

class _StatusCard extends StatelessWidget {
  final LocResult result;
  final LocConfig cfg;
  const _StatusCard({required this.result, required this.cfg});

  @override
  Widget build(BuildContext context) {
    final tt = Theme.of(context).textTheme;
    final cs = Theme.of(context).colorScheme;
    final p = result.smooth;
    final need = cfg.method == LocMethod.trilateration ? 3 : 1;
    final ok = p != null && result.usedBeacons >= need;
    final snapped = p == null ? null : snapToGrid(p, cfg.gridStep);
    return Card(
      color: ok ? cs.primaryContainer : null,
      child: Padding(
        padding: const EdgeInsets.all(16),
        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          Text(ok ? 'Bạn đang ở' : 'Chưa định vị được',
              style: tt.labelLarge?.copyWith(color: ok ? cs.onPrimaryContainer : null)),
          const SizedBox(height: 2),
          Text(ok ? (result.room?.name ?? '—') : 'Cần ≥ $need beacon',
              style: tt.headlineMedium?.copyWith(
                  fontWeight: FontWeight.w600, color: ok ? cs.onPrimaryContainer : null)),
          const SizedBox(height: 6),
          Wrap(spacing: 16, runSpacing: 4, children: [
            if (snapped != null)
              Text('Tọa độ (${fmtGrid(snapped.x)}, ${fmtGrid(snapped.y)})',
                  style: tt.titleSmall?.copyWith(color: ok ? cs.onPrimaryContainer : null)),
            if (p != null)
              Text('ước lượng (${fmtM(p.x)}, ${fmtM(p.y)}) m',
                  style: tt.bodySmall?.copyWith(color: ok ? cs.onPrimaryContainer : null)),
            Text('${result.usedBeacons}/${cfg.beacons.length} beacon',
                style: tt.bodySmall?.copyWith(color: ok ? cs.onPrimaryContainer : null)),
          ]),
        ]),
      ),
    );
  }
}

/* ---------------------------------------------------------------- */

class _MapPainter extends CustomPainter {
  final LocConfig cfg;
  final Locator loc;
  final Vec2? picked;
  final Color fg;
  final Color grid;

  _MapPainter({required this.cfg, required this.loc, required this.picked, required this.fg, required this.grid});

  static const double pad = 22;

  static double _scale(Size s, LocConfig c) =>
      ((s.width - 2 * pad) / c.width).clamp(1.0, double.infinity).toDouble();

  /// Toa do the gioi (m, y huong len) -> pixel
  static Offset toScreen(Vec2 p, Size s, LocConfig c) {
    final k = _scale(s, c);
    return Offset(pad + p.x * k, pad + (c.height - p.y) * k);
  }

  static Vec2 toWorld(Offset o, Size s, LocConfig c) {
    final k = _scale(s, c);
    return Vec2((o.dx - pad) / k, c.height - (o.dy - pad) / k);
  }

  void _text(Canvas canvas, String s, Offset at, Color color, {double size = 11, bool center = true, FontWeight? w}) {
    final tp = TextPainter(
      text: TextSpan(text: s, style: TextStyle(color: color, fontSize: size, fontWeight: w)),
      textDirection: TextDirection.ltr,
    )..layout();
    tp.paint(canvas, center ? at - Offset(tp.width / 2, tp.height / 2) : at);
  }

  @override
  void paint(Canvas canvas, Size size) {
    final k = _scale(size, cfg);
    final area = Rect.fromPoints(toScreen(Vec2(0, cfg.height), size, cfg), toScreen(Vec2(cfg.width, 0), size, cfg));

    // nen + luoi
    canvas.drawRect(area, Paint()..color = grid.withValues(alpha: 0.15));
    final gp = Paint()
      ..color = grid
      ..strokeWidth = 0.7;
    for (double x = 0; x <= cfg.width + 1e-6; x += cfg.gridStep) {
      final a = toScreen(Vec2(x, 0), size, cfg), b = toScreen(Vec2(x, cfg.height), size, cfg);
      canvas.drawLine(a, b, gp);
      _text(canvas, fmtGrid(x), a + const Offset(0, 11), fg.withValues(alpha: 0.6), size: 10);
    }
    for (double y = 0; y <= cfg.height + 1e-6; y += cfg.gridStep) {
      final a = toScreen(Vec2(0, y), size, cfg), b = toScreen(Vec2(cfg.width, y), size, cfg);
      canvas.drawLine(a, b, gp);
      _text(canvas, fmtGrid(y), a - const Offset(11, 0), fg.withValues(alpha: 0.6), size: 10);
    }

    // phong (ranh gioi bang keo)
    final tape = Paint()
      ..color = kTape
      ..style = PaintingStyle.stroke
      ..strokeWidth = 2.5;
    final current = loc.result.room;
    for (final r in cfg.rooms) {
      final rect = Rect.fromPoints(toScreen(Vec2(r.x0, r.y0), size, cfg), toScreen(Vec2(r.x1, r.y1), size, cfg));
      if (identical(r, current) && loc.result.smooth != null) {
        canvas.drawRect(rect, Paint()..color = kUser.withValues(alpha: 0.10));
      }
      canvas.drawRect(rect, tape);
      _text(canvas, r.name, rect.topLeft + const Offset(5, 4), kTape, center: false, w: FontWeight.w600);
    }

    // van tay da ghi
    for (final f in cfg.fingerprints) {
      canvas.drawCircle(toScreen(f.pos, size, cfg), 3, Paint()..color = fg.withValues(alpha: 0.35));
    }

    // beacon + vong tron khoang cach
    for (var i = 0; i < cfg.beacons.length; i++) {
      final b = cfg.beacons[i];
      final c = toScreen(b.pos, size, cfg);
      final d = loc.distanceOf(b);
      if (d != null && cfg.method == LocMethod.trilateration) {
        canvas.drawCircle(
            c,
            d * k,
            Paint()
              ..color = kBeacon.withValues(alpha: 0.45)
              ..style = PaintingStyle.stroke
              ..strokeWidth = 1);
      }
      final alive = d != null || (cfg.method == LocMethod.fingerprint && loc.liveRssi().containsKey(b.name));
      canvas.drawRRect(
          RRect.fromRectAndRadius(Rect.fromCenter(center: c, width: 18, height: 14), const Radius.circular(3)),
          Paint()..color = alive ? kBeacon : grid);
      _text(canvas, 'B${i + 1}', c, Colors.white, size: 9, w: FontWeight.w700);
    }

    // diem that da chon
    if (picked != null) {
      final c = toScreen(picked!, size, cfg);
      final p = Paint()
        ..color = fg
        ..strokeWidth = 2;
      canvas.drawLine(c - const Offset(7, 7), c + const Offset(7, 7), p);
      canvas.drawLine(c - const Offset(7, -7), c + const Offset(7, -7), p);
    }

    // vi tri nguoi dung: diem tho (nho, mo) + diem da lam muot
    final raw = loc.result.raw, sm = loc.result.smooth;
    if (raw != null) {
      canvas.drawCircle(toScreen(raw, size, cfg), 4, Paint()..color = kUser.withValues(alpha: 0.35));
    }
    if (sm != null) {
      final c = toScreen(sm, size, cfg);
      canvas.drawCircle(c, 11, Paint()..color = kUser.withValues(alpha: 0.25));
      canvas.drawCircle(c, 7, Paint()..color = kUser);
    }
  }

  @override
  bool shouldRepaint(covariant _MapPainter old) => true;
}

/* ---------------------------------------------------------------- */

class _BeaconTile extends StatelessWidget {
  final int index;
  final BeaconCfg b;
  final Locator loc;
  const _BeaconTile({required this.index, required this.b, required this.loc});

  @override
  Widget build(BuildContext context) {
    final tt = Theme.of(context).textTheme;
    final st = loc.states[b.name];
    final fresh = st != null && loc.isFresh(st);
    final d = loc.distanceOf(b);
    final GtmtPacket? p = st?.packet;

    Widget sensor(String label, SensorValue v) => Expanded(
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            Text(label, style: tt.labelSmall),
            Text(v.valid ? '${v.temp!.toStringAsFixed(1)} °C · ${v.rh!.toStringAsFixed(0)} %' : '—',
                style: tt.titleSmall),
          ]),
        );

    return Card(
      margin: const EdgeInsets.only(bottom: 8),
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          Row(children: [
            Container(
              padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 2),
              decoration: BoxDecoration(color: fresh ? kBeacon : Colors.grey, borderRadius: BorderRadius.circular(4)),
              child: Text('B${index + 1}', style: const TextStyle(color: Colors.white, fontWeight: FontWeight.w700)),
            ),
            const SizedBox(width: 8),
            Expanded(
                child: Text(b.name.isEmpty ? '(chưa gán)' : b.name,
                    style: tt.titleSmall?.copyWith(fontWeight: FontWeight.w600))),
            Text('đặt tại (${fmtGrid(b.x)}, ${fmtGrid(b.y)})', style: tt.bodySmall),
          ]),
          const SizedBox(height: 6),
          Text(
            st == null
                ? 'Chưa nhận gói nào'
                : fresh
                    ? 'RSSI ${st.lastRaw} dBm → lọc ${st.filtered!.toStringAsFixed(1)} dBm · cách ~${d == null ? '—' : fmtM(d)} m'
                    : 'Mất tín hiệu',
            style: tt.bodySmall,
          ),
          if (p != null) ...[
            const SizedBox(height: 8),
            Row(children: [sensor('HTU21/Si7021 · I²C', p.si), sensor('DHT22 · 1-Wire', p.dht)]),
          ],
        ]),
      ),
    );
  }
}

/* ---------------------------------------------------------------- */

class _EvalSection extends StatelessWidget {
  final Locator loc;
  final void Function(String) onSnack;
  const _EvalSection({required this.loc, required this.onSnack});

  @override
  Widget build(BuildContext context) {
    final tt = Theme.of(context).textTheme;
    final ev = loc.evals;

    String summary(LocMethod m) {
      final xs = ev.where((e) => e.method == m).toList();
      if (xs.isEmpty) return '—';
      final err = xs.map((e) => e.meanError).reduce((a, b) => a + b) / xs.length;
      final hit = xs.map((e) => e.roomHitRate).reduce((a, b) => a + b) / xs.length;
      return '${xs.length} điểm · sai số TB ${fmtM(err)} m · đúng phòng ${(hit * 100).round()}%';
    }

    return Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
      Row(children: [
        Expanded(child: Text('Đánh giá sai số', style: tt.titleMedium)),
        TextButton.icon(
          onPressed: ev.isEmpty
              ? null
              : () {
                  Clipboard.setData(ClipboardData(text: loc.evalCsv()));
                  onSnack('Đã sao chép CSV. Dán vào Excel để vẽ biểu đồ.');
                },
          icon: const Icon(Icons.copy, size: 18),
          label: const Text('Sao chép CSV'),
        ),
        IconButton(
          tooltip: 'Xóa kết quả',
          onPressed: ev.isEmpty
              ? null
              : () {
                  ev.clear();
                  loc.save();
                },
          icon: const Icon(Icons.delete_outline),
        ),
      ]),
      Text('Trilateration: ${summary(LocMethod.trilateration)}', style: tt.bodySmall),
      Text('Vân tay (KNN): ${summary(LocMethod.fingerprint)}', style: tt.bodySmall),
      const SizedBox(height: 6),
      for (final e in ev.reversed)
        ListTile(
          dense: true,
          contentPadding: EdgeInsets.zero,
          leading: Icon(e.method == LocMethod.trilateration ? Icons.change_history : Icons.fingerprint),
          title: Text('Thật (${fmtGrid(e.truth.x)}, ${fmtGrid(e.truth.y)}) → ước lượng ${e.estimate}'),
          subtitle: Text('Sai số TB ${fmtM(e.meanError)} m · ${e.truthRoom} đúng ${(e.roomHitRate * 100).round()}% · ${e.samples} mẫu'),
        ),
    ]);
  }
}
