// locator.dart - Bo dinh vi: nhan RSSI tu ScanService, loc, tinh vi tri moi 300 ms.
//
// Ngoai ra co che do "thu mau" (capture) trong N giay de:
//   - hieu chinh RSSI o 1 m / he so n
//   - ghi van tay RSSI (fingerprint) tai 1 diem
//   - do sai so dinh vi tai 1 diem biet truoc (danh gia he thong)
import 'dart:async';
import 'dart:math' as math;

import 'package:flutter/foundation.dart';

import '../gtmt_packet.dart';
import '../scan_service.dart';
import 'loc_config.dart';
import 'loc_math.dart';

class BeaconState {
  final Kalman1D kf;
  double? filtered;    // RSSI sau loc
  int lastRaw = 0;
  DateTime? lastTime;
  int count = 0;
  GtmtPacket? packet;  // du lieu cam bien moi nhat
  BeaconState(double q, double r) : kf = Kalman1D(q: q, r: r);
}

class LocResult {
  final Vec2? raw;       // vi tri tinh duoc o lan nay
  final Vec2? smooth;    // sau khi lam muot
  final RoomRect? room;
  final int usedBeacons;
  final LocMethod method;
  const LocResult(this.raw, this.smooth, this.room, this.usedBeacons, this.method);
  static const empty = LocResult(null, null, null, 0, LocMethod.trilateration);
}

class CaptureResult {
  final Map<String, double> meanRssi;     // RSSI trung binh (THO, chua loc) theo beacon
  final Map<String, int> counts;
  final List<Vec2> positions;             // cac vi tri uoc luong trong luc thu
  const CaptureResult(this.meanRssi, this.counts, this.positions);

  Vec2? get meanPosition {
    if (positions.isEmpty) return null;
    var s = const Vec2(0, 0);
    for (final p in positions) {
      s = s + p;
    }
    return s * (1 / positions.length);
  }
}

/// Ket qua do sai so tai 1 diem
class EvalPoint {
  final Vec2 truth;
  final Vec2 estimate;      // vi tri trung binh trong luc do
  final double meanError;   // sai so trung binh cua tung lan uoc luong (m)
  final String truthRoom;
  final double roomHitRate; // ti le lan uoc luong ra dung phong
  final LocMethod method;
  final int samples;
  const EvalPoint(this.truth, this.estimate, this.meanError, this.truthRoom, this.roomHitRate, this.method,
      this.samples);
}

class Locator extends ChangeNotifier {
  Locator(this.scan);

  final ScanService scan;
  LocConfig cfg = LocConfig.defaults();
  bool loaded = false;
  final Map<String, BeaconState> states = {};
  LocResult result = LocResult.empty;
  final List<EvalPoint> evals = [];

  StreamSubscription<RssiEvent>? _sub;
  Timer? _timer;

  // trang thai thu mau
  _Capture? _cap;
  double get captureProgress => _cap == null ? 0 : _cap!.progress;
  bool get capturing => _cap != null;

  Future<void> init() async {
    cfg = await LocConfig.load();
    loaded = true;
    _sub = scan.events.listen(_onEvent);
    _timer = Timer.periodic(const Duration(milliseconds: 300), (_) => _compute());
    notifyListeners();
  }

  Future<void> save() async {
    await cfg.save();
    notifyListeners();
  }

  /// Goi sau khi doi tham so loc -> tao lai bo loc
  void resetFilters() {
    states.clear();
    result = LocResult.empty;
    notifyListeners();
  }

  void _onEvent(RssiEvent e) {
    final st = states.putIfAbsent(e.name, () => BeaconState(cfg.kalmanQ, cfg.kalmanR));
    st.filtered = st.kf.update(e.rssi.toDouble());
    st.lastRaw = e.rssi;
    st.lastTime = e.time;
    st.count++;
    st.packet = e.packet;
    _cap?.addRssi(e.name, e.rssi);
  }

  @visibleForTesting
  void debugInject(RssiEvent e) => _onEvent(e);

  @visibleForTesting
  void debugCompute() => _compute();

  bool isFresh(BeaconState s) =>
      s.lastTime != null && DateTime.now().difference(s.lastTime!).inMilliseconds < cfg.timeoutS * 1000;

  /// RSSI da loc cua cac beacon da gan & con song
  Map<String, double> liveRssi() {
    final m = <String, double>{};
    for (final b in cfg.beacons) {
      final s = states[b.name];
      if (b.name.isNotEmpty && s != null && s.filtered != null && isFresh(s)) m[b.name] = s.filtered!;
    }
    return m;
  }

  double? distanceOf(BeaconCfg b) {
    final s = states[b.name];
    if (s == null || s.filtered == null || !isFresh(s)) return null;
    return rssiToDistance(s.filtered!, b.rssiAt1m, cfg.pathLossN);
  }

  Vec2? estimate() {
    if (cfg.method == LocMethod.fingerprint) {
      return knnLocate(cfg.fingerprints, liveRssi(), k: cfg.knnK);
    }
    final meas = <RangeMeas>[];
    for (final b in cfg.beacons) {
      final d = distanceOf(b);
      if (d != null) meas.add(RangeMeas(b.pos, d));
    }
    final p = trilaterate(meas);
    return p == null ? null : clampTo(p, cfg.width, cfg.height);
  }

  void _compute() {
    final used = liveRssi().length;
    final raw = estimate();
    Vec2? smooth;
    if (raw != null) {
      final prev = result.smooth;
      final a = cfg.smoothing.clamp(0.05, 1.0);
      smooth = prev == null ? raw : prev + (raw - prev) * a;
      _cap?.addPos(raw);
    }
    result = LocResult(raw, smooth, smooth == null ? null : roomAt(cfg.rooms, smooth), used, cfg.method);
    _cap?.tick();
    notifyListeners();
  }

  /// Thu mau trong [d]. Tra ve RSSI trung binh tung beacon va cac vi tri uoc luong.
  Future<CaptureResult> capture(Duration d) {
    if (_cap != null) return Future.error(StateError('Đang thu mẫu'));
    final c = _Capture(d);
    _cap = c;
    notifyListeners();
    return c.done.future.whenComplete(() {
      _cap = null;
      notifyListeners();
    });
  }

  /// Hieu chinh A (RSSI o 1 m) cua 1 beacon: dung cach beacon 1 m, thu 8 s
  Future<double?> calibrate1m(BeaconCfg b) async {
    final r = await capture(const Duration(seconds: 8));
    final v = r.meanRssi[b.name];
    if (v == null) return null;
    b.rssiAt1m = double.parse(v.toStringAsFixed(1));
    await save();
    return b.rssiAt1m;
  }

  /// Do he so n: dung cach beacon [dist] m (> 1 m), thu 8 s
  Future<double?> measurePathLoss(BeaconCfg b, double dist) async {
    final r = await capture(const Duration(seconds: 8));
    final v = r.meanRssi[b.name];
    if (v == null) return null;
    cfg.pathLossN = double.parse(calibrateN(b.rssiAt1m, v, dist).toStringAsFixed(2));
    await save();
    return cfg.pathLossN;
  }

  /// Ghi van tay RSSI tai diem [pos] (thu 6 s)
  Future<Fingerprint?> recordFingerprint(Vec2 pos) async {
    final r = await capture(const Duration(seconds: 6));
    final names = cfg.beacons.map((b) => b.name).where((n) => n.isNotEmpty).toSet();
    final m = Map<String, double>.fromEntries(r.meanRssi.entries.where((e) => names.contains(e.key)));
    if (m.isEmpty) return null;
    final f = Fingerprint(pos, m);
    cfg.fingerprints.add(f);
    await save();
    return f;
  }

  /// Do sai so tai diem that [truth] trong 10 s voi phuong phap hien tai
  Future<EvalPoint?> evaluateAt(Vec2 truth) async {
    final r = await capture(const Duration(seconds: 10));
    if (r.positions.isEmpty) return null;
    final truthRoom = roomAt(cfg.rooms, truth);
    var errSum = 0.0;
    var hit = 0;
    for (final p in r.positions) {
      errSum += p.dist(truth);
      if (roomAt(cfg.rooms, p) == truthRoom) hit++;
    }
    final e = EvalPoint(truth, r.meanPosition!, errSum / r.positions.length, truthRoom?.name ?? '-',
        hit / r.positions.length, cfg.method, r.positions.length);
    evals.add(e);
    notifyListeners();
    return e;
  }

  /// Xuat ket qua danh gia dang CSV (dan vao Excel de ve bieu do cho bao cao)
  String evalCsv() {
    final b = StringBuffer('phuong_phap,x_that,y_that,x_uoc_luong,y_uoc_luong,sai_so_tb_m,phong_that,ti_le_dung_phong,so_mau\n');
    for (final e in evals) {
      b.writeln([
        e.method == LocMethod.trilateration ? 'trilateration' : 'fingerprint_knn',
        e.truth.x, e.truth.y,
        e.estimate.x.toStringAsFixed(2), e.estimate.y.toStringAsFixed(2),
        e.meanError.toStringAsFixed(3),
        e.truthRoom,
        e.roomHitRate.toStringAsFixed(2),
        e.samples,
      ].join(','));
    }
    return b.toString();
  }

  @override
  void dispose() {
    _sub?.cancel();
    _timer?.cancel();
    super.dispose();
  }
}

class _Capture {
  final Duration dur;
  final DateTime start = DateTime.now();
  final Map<String, List<int>> rssi = {};
  final List<Vec2> pos = [];
  final done = Completer<CaptureResult>();

  _Capture(this.dur);

  double get progress =>
      math.min(1.0, DateTime.now().difference(start).inMilliseconds / dur.inMilliseconds);

  void addRssi(String name, int v) => rssi.putIfAbsent(name, () => []).add(v);
  void addPos(Vec2 p) => pos.add(p);

  void tick() {
    if (done.isCompleted || progress < 1) return;
    final mean = <String, double>{};
    final counts = <String, int>{};
    rssi.forEach((k, v) {
      mean[k] = v.reduce((a, b) => a + b) / v.length;
      counts[k] = v.length;
    });
    done.complete(CaptureResult(mean, counts, List.unmodifiable(pos)));
  }
}
