// scan_service.dart - Quet BLE dung chung cho ca app (man hinh Thiet bi va Dinh vi).
//
// - Giu danh sach thiet bi (DeviceTrack) va trang thai Bluetooth
// - Phat ra luong RssiEvent cho moi goi quang ba MOI cua thiet bi GTMT
//   -> bo dinh vi (Locator) dung luong nay de loc RSSI
import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter_blue_plus/flutter_blue_plus.dart';

import 'gtmt_packet.dart';

class Sample {
  final DateTime t;
  final GtmtPacket p;
  Sample(this.t, this.p);
}

/// 1 goi quang ba moi cua thiet bi GTMT
class RssiEvent {
  final String name;
  final int rssi;
  final DateTime time;
  final GtmtPacket packet;
  const RssiEvent(this.name, this.rssi, this.time, this.packet);
}

class DeviceTrack {
  final String id;
  String name = '';
  int rssi = 0;
  DateTime lastSeen = DateTime.now();
  DateTime? lastAdvTime;     // timeStamp cua goi gan nhat (de phat hien goi moi)
  GtmtPacket? packet;
  int packets = 0;           // so goi quang ba nhan duoc
  int updates = 0;           // so lan seq thay doi (du lieu moi)
  int missed = 0;            // so lan cap nhat bi bo lo (seq nhay > 1)
  double? avgGapMs;          // trung binh khoang cach giua 2 goi nhan duoc
  final List<Sample> history = [];
  final List<int> rssiHistory = [];

  // ---- Bao mat (goi v2) ----
  int micFail = 0;           // so goi sai MIC (sai khoa / bi sua)
  int replay = 0;            // so goi bi tu choi vi phat lai
  String? lastSecEvent;      // canh bao gan nhat
  DateTime? lastSecTime;
  int? _lastBadCtr, _lastReplayCtr;

  /// ctr lon nhat da chap nhan theo src - dung chung moi thiet bi
  /// (ke tan cong phat lai bang dia chi MAC khac van bi bat)
  static final Map<int, int> replayTable = {};

  DeviceTrack(this.id);

  bool get isGtmt => packet != null;

  /// Tra ve true neu day la goi moi
  bool onAdvert(ScanResult r) {
    final ts = r.timeStamp;
    if (lastAdvTime != null && !ts.isAfter(lastAdvTime!)) {
      return false; // khong phai goi moi
    }
    if (lastAdvTime != null) {
      final gap = ts.difference(lastAdvTime!).inMilliseconds.toDouble();
      if (gap > 0 && gap < 60000) {
        avgGapMs = avgGapMs == null ? gap : avgGapMs! * 0.9 + gap * 0.1; // trung binh truot
      }
    }
    lastAdvTime = ts;
    lastSeen = DateTime.now();
    packets++;
    rssi = r.rssi;
    rssiHistory.add(r.rssi);
    if (rssiHistory.length > 120) rssiHistory.removeAt(0);
    final n = r.advertisementData.advName;
    if (n.isNotEmpty) name = n;

    final p = GtmtPacket.parse(r.advertisementData.manufacturerData);
    if (p == null) return true;

    // ---- Goi v2 (ma hoa): kiem tra MIC va chong phat lai ----
    if (p.secure) {
      if (p.sec == SecState.badMic) {
        // Sai khoa / goi bi sua: KHONG dung du lieu, chi dem
        if (p.ctr != _lastBadCtr) micFail++;
        _lastBadCtr = p.ctr;
        lastSecEvent = 'Sai MIC (src ${p.srcHex}, ctr ${p.ctr})';
        lastSecTime = DateTime.now();
        packet ??= p; // chua tung co goi dung -> van hien the de thay loi
        return true;
      }
      final last = replayTable[p.src!];
      if (last != null && p.ctr! < last) {
        // ctr cu hon goi da nhan -> goi bi phat lai: tu choi
        if (p.ctr != _lastReplayCtr) replay++;
        _lastReplayCtr = p.ctr;
        lastSecEvent = 'Phát lại (ctr ${p.ctr} < $last)';
        lastSecTime = DateTime.now();
        return true;
      }
      replayTable[p.src!] = p.ctr!;
      if (packet != null && packet!.secure && packet!.sec == SecState.ok && p.ctr == packet!.ctr) {
        packet = p; // cung 1 lan do (sensor phat lap lai) -> khong phai du lieu moi
        return true;
      }
    }

    if (packet == null || p.seq != packet!.seq || p.version != packet!.version ||
        packet!.sec == SecState.badMic) {
      if (packet != null && packet!.sec != SecState.badMic && p.version == packet!.version) {
        final jump = (p.seq - packet!.seq) & 0xFF;
        if (jump > 1 && jump < 128) missed += jump - 1;
      }
      updates++;
      history.add(Sample(DateTime.now(), p));
      if (history.length > 200) history.removeAt(0);
    }
    packet = p;
    return true;
  }
}

class ScanService extends ChangeNotifier {
  ScanService._();
  static final ScanService instance = ScanService._();

  final Map<String, DeviceTrack> devices = {};
  BluetoothAdapterState adapter = BluetoothAdapterState.unknown;
  bool scanning = false;
  String? error;

  final _events = StreamController<RssiEvent>.broadcast();
  Stream<RssiEvent> get events => _events.stream;

  StreamSubscription<List<ScanResult>>? _scanSub;
  StreamSubscription<BluetoothAdapterState>? _adapterSub;
  StreamSubscription<bool>? _isScanningSub;
  Timer? _uiTimer;
  bool _dirty = false;
  bool _started = false;

  /// Goi 1 lan khi app khoi dong
  void init() {
    if (_started) return;
    _started = true;
    _adapterSub = FlutterBluePlus.adapterState.listen((s) {
      adapter = s;
      notifyListeners();
      if (s == BluetoothAdapterState.on && !scanning) start();
    });
    _isScanningSub = FlutterBluePlus.isScanning.listen((v) {
      scanning = v;
      notifyListeners();
    });
    _scanSub = FlutterBluePlus.onScanResults.listen((results) {
      for (final r in results) {
        final id = r.device.remoteId.str;
        final d = devices.putIfAbsent(id, () => DeviceTrack(id));
        if (d.onAdvert(r) && d.isGtmt && d.name.isNotEmpty) {
          _events.add(RssiEvent(d.name, r.rssi, DateTime.now(), d.packet!));
        }
      }
      _dirty = true;
    }, onError: (e) {
      error = '$e';
      notifyListeners();
    });
    // Cap nhat giao dien toi da 2 lan/giay de khong giat
    _uiTimer = Timer.periodic(const Duration(milliseconds: 500), (_) {
      if (_dirty) {
        _dirty = false;
        notifyListeners();
      }
    });
  }

  Future<void> start() async {
    error = null;
    notifyListeners();
    try {
      if (await FlutterBluePlus.isSupported == false) {
        error = 'Thiết bị không hỗ trợ Bluetooth LE';
        notifyListeners();
        return;
      }
      // continuousUpdates: bao ve moi goi quang ba (khong chi lan dau thay thiet bi)
      await FlutterBluePlus.startScan(
        continuousUpdates: true,
        removeIfGone: const Duration(seconds: 30),
        androidScanMode: AndroidScanMode.lowLatency,
      );
    } catch (e) {
      error = 'Không quét được: $e';
      notifyListeners();
    }
  }

  Future<void> stop() => FlutterBluePlus.stopScan();

  Future<void> toggle() => scanning ? stop() : start();

  void clear() {
    devices.clear();
    DeviceTrack.replayTable.clear();
    notifyListeners();
  }

  /// Ten cac thiet bi GTMT dang thay (de gan vao beacon)
  List<String> get gtmtNames {
    final s = devices.values.where((d) => d.isGtmt && d.name.isNotEmpty).map((d) => d.name).toSet().toList();
    s.sort();
    return s;
  }

  DeviceTrack? byName(String name) {
    for (final d in devices.values) {
      if (d.name == name && d.isGtmt) return d;
    }
    return null;
  }

  @override
  void dispose() {
    _uiTimer?.cancel();
    _scanSub?.cancel();
    _adapterSub?.cancel();
    _isScanningSub?.cancel();
    _events.close();
    super.dispose();
  }
}
