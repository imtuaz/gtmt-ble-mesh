// loc_setup_page.dart - Cai dat he thong dinh vi: khu vuc, gan beacon, hieu chinh, phong, tham so loc.
import 'package:flutter/material.dart';

import '../scan_service.dart';
import 'capture_dialog.dart';
import 'loc_config.dart';
import 'loc_math.dart';
import 'locator.dart';

class LocSetupPage extends StatefulWidget {
  final Locator loc;
  const LocSetupPage({super.key, required this.loc});

  @override
  State<LocSetupPage> createState() => _LocSetupPageState();
}

class _LocSetupPageState extends State<LocSetupPage> {
  int _gen = 0; // tang len de dung lai cac o nhap khi doi hang loat

  Locator get loc => widget.loc;
  LocConfig get cfg => loc.cfg;

  void _changed({bool rebuildFields = false, bool resetFilters = false}) {
    loc.save();
    if (resetFilters) loc.resetFilters();
    setState(() {
      if (rebuildFields) _gen++;
    });
  }

  void _snack(String s) => ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(s)));

  Widget _num(String label, double value, void Function(double) set,
      {String? suffix, bool reset = false, double? min, double? max}) {
    return SizedBox(
      width: 104,
      child: TextFormField(
        key: ValueKey('$label-$_gen'),
        initialValue: fmtNum(value),
        keyboardType: const TextInputType.numberWithOptions(decimal: true, signed: true),
        decoration: InputDecoration(labelText: label, suffixText: suffix, isDense: true, border: const OutlineInputBorder()),
        onChanged: (s) {
          final v = double.tryParse(s.replaceAll(',', '.'));
          if (v == null || (min != null && v < min) || (max != null && v > max)) return;
          set(v);
          loc.save();
          if (reset) loc.resetFilters();
        },
      ),
    );
  }

  Widget _section(String title, List<Widget> children, {String? hint}) {
    final tt = Theme.of(context).textTheme;
    return Card(
      margin: const EdgeInsets.only(bottom: 12),
      child: Padding(
        padding: const EdgeInsets.all(14),
        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          Text(title, style: tt.titleMedium),
          if (hint != null) ...[const SizedBox(height: 4), Text(hint, style: tt.bodySmall)],
          const SizedBox(height: 12),
          ...children,
        ]),
      ),
    );
  }

  Future<void> _cal1m(BeaconCfg b) async {
    if (b.name.isEmpty) return _snack('Chọn thiết bị cho beacon này trước.');
    final v = await runWithCaptureDialog(context, loc, 'Hiệu chỉnh 1 m – ${b.name}',
        'Cầm điện thoại cách beacon đúng 1 m, hướng về phía beacon, đứng yên 8 giây.', () => loc.calibrate1m(b));
    if (!mounted) return;
    _snack(v == null ? 'Không nhận được gói nào từ ${b.name}.' : 'RSSI tại 1 m = ${v.toStringAsFixed(1)} dBm');
    _changed(rebuildFields: true, resetFilters: true);
  }

  Future<void> _calN(BeaconCfg b) async {
    if (b.name.isEmpty) return _snack('Chọn thiết bị cho beacon này trước.');
    final ctrl = TextEditingController(text: '3');
    final d = await showDialog<double>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('Đo hệ số suy hao n'),
        content: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.start, children: [
          Text('Hiệu chỉnh 1 m cho ${b.name} trước, rồi đứng cách beacon một khoảng d (> 1 m).'),
          const SizedBox(height: 12),
          TextField(
            controller: ctrl,
            keyboardType: const TextInputType.numberWithOptions(decimal: true),
            decoration: const InputDecoration(labelText: 'Khoảng cách d', suffixText: 'm', border: OutlineInputBorder()),
          ),
        ]),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx), child: const Text('Hủy')),
          FilledButton(
              onPressed: () => Navigator.pop(ctx, double.tryParse(ctrl.text.replaceAll(',', '.'))),
              child: const Text('Bắt đầu đo')),
        ],
      ),
    );
    if (d == null || !mounted) return;
    if (d <= 1.05) return _snack('Khoảng cách phải lớn hơn 1 m.');
    final n = await runWithCaptureDialog(context, loc, 'Đo n – ${b.name}', 'Đứng yên cách beacon ${fmtNum(d)} m trong 8 giây.',
        () => loc.measurePathLoss(b, d));
    if (!mounted) return;
    _snack(n == null ? 'Không nhận được gói nào từ ${b.name}.' : 'Hệ số suy hao n = ${n.toStringAsFixed(2)}');
    _changed(rebuildFields: true, resetFilters: true);
  }

  @override
  Widget build(BuildContext context) {
    return AnimatedBuilder(
      animation: Listenable.merge([loc, ScanService.instance]),
      builder: (context, _) {
        final names = ScanService.instance.gtmtNames;
        final tt = Theme.of(context).textTheme;
        return Scaffold(
          appBar: AppBar(title: const Text('Cài đặt định vị')),
          body: ListView(padding: const EdgeInsets.fromLTRB(12, 8, 12, 32), children: [
            _section('Khu vực', hint: 'Đo bằng thước dây rồi nhập kích thước thật. Gốc (0, 0) ở góc dưới bên trái.', [
              Wrap(spacing: 10, runSpacing: 10, children: [
                _num('Ngang', cfg.width, (v) => cfg.width = v, suffix: 'm', min: 0.5, max: 50),
                _num('Dọc', cfg.height, (v) => cfg.height = v, suffix: 'm', min: 0.5, max: 50),
                _num('Bước lưới', cfg.gridStep, (v) => cfg.gridStep = v, suffix: 'm', min: 0.25, max: 10),
              ]),
              const SizedBox(height: 10),
              Wrap(spacing: 8, runSpacing: 8, children: [
                OutlinedButton.icon(
                  icon: const Icon(Icons.grid_view),
                  label: const Text('Chia 4 phòng đều'),
                  onPressed: () {
                    cfg.rooms = LocConfig.quadRooms(cfg.width, cfg.height);
                    _changed(rebuildFields: true);
                  },
                ),
                OutlinedButton.icon(
                  icon: const Icon(Icons.crop_free),
                  label: const Text('Đặt 3 beacon vào 3 góc'),
                  onPressed: () {
                    final pos = [Vec2(0, cfg.height), Vec2(cfg.width, cfg.height), Vec2(cfg.width, 0)];
                    for (var i = 0; i < cfg.beacons.length && i < 3; i++) {
                      cfg.beacons[i].x = pos[i].x;
                      cfg.beacons[i].y = pos[i].y;
                    }
                    _changed(rebuildFields: true);
                  },
                ),
              ]),
            ]),
            _section('Beacon',
                hint: 'Chọn tên GTMT-xxxx đang hiện trên LCD của từng board. '
                    'Hiệu chỉnh 1 m cho từng beacon để định vị chính xác hơn.',
                [
                  for (var i = 0; i < cfg.beacons.length; i++) ...[
                    if (i > 0) const Divider(height: 24),
                    Row(children: [
                      Text('B${i + 1}', style: tt.titleSmall),
                      const SizedBox(width: 12),
                      Expanded(
                        child: DropdownButton<String>(
                          isExpanded: true,
                          value: cfg.beacons[i].name,
                          items: [
                            const DropdownMenuItem(value: '', child: Text('(chưa gán)')),
                            for (final n in {...names, if (cfg.beacons[i].name.isNotEmpty) cfg.beacons[i].name})
                              DropdownMenuItem(value: n, child: Text(n)),
                          ],
                          onChanged: (v) {
                            cfg.beacons[i].name = v ?? '';
                            _changed();
                          },
                        ),
                      ),
                      IconButton(
                        tooltip: 'Xóa beacon',
                        icon: const Icon(Icons.remove_circle_outline),
                        onPressed: cfg.beacons.length <= 1
                            ? null
                            : () {
                                cfg.beacons.removeAt(i);
                                _changed(rebuildFields: true);
                              },
                      ),
                    ]),
                    const SizedBox(height: 8),
                    Wrap(spacing: 10, runSpacing: 10, children: [
                      _num('x', cfg.beacons[i].x, (v) => cfg.beacons[i].x = v, suffix: 'm'),
                      _num('y', cfg.beacons[i].y, (v) => cfg.beacons[i].y = v, suffix: 'm'),
                      _num('RSSI 1 m', cfg.beacons[i].rssiAt1m, (v) => cfg.beacons[i].rssiAt1m = v,
                          suffix: 'dBm', min: -100, max: -20),
                    ]),
                    const SizedBox(height: 8),
                    Wrap(spacing: 8, runSpacing: 8, children: [
                      FilledButton.tonal(
                          onPressed: loc.capturing ? null : () => _cal1m(cfg.beacons[i]), child: const Text('Hiệu chỉnh 1 m')),
                      OutlinedButton(
                          onPressed: loc.capturing ? null : () => _calN(cfg.beacons[i]), child: const Text('Đo hệ số n')),
                    ]),
                  ],
                  const SizedBox(height: 12),
                  TextButton.icon(
                    icon: const Icon(Icons.add),
                    label: const Text('Thêm beacon'),
                    onPressed: () {
                      cfg.beacons.add(BeaconCfg(x: cfg.width / 2, y: cfg.height / 2));
                      _changed(rebuildFields: true);
                    },
                  ),
                ]),
            _section('Phòng', hint: 'Mỗi phòng là 1 hình chữ nhật từ (x0, y0) tới (x1, y1).', [
              for (var i = 0; i < cfg.rooms.length; i++) ...[
                if (i > 0) const SizedBox(height: 14),
                Row(children: [
                  Expanded(
                    child: TextFormField(
                      key: ValueKey('room-name-$i-$_gen'),
                      initialValue: cfg.rooms[i].name,
                      decoration: const InputDecoration(labelText: 'Tên phòng', isDense: true, border: OutlineInputBorder()),
                      onChanged: (s) {
                        cfg.rooms[i].name = s;
                        loc.save();
                      },
                    ),
                  ),
                  IconButton(
                    tooltip: 'Xóa phòng',
                    icon: const Icon(Icons.remove_circle_outline),
                    onPressed: () {
                      cfg.rooms.removeAt(i);
                      _changed(rebuildFields: true);
                    },
                  ),
                ]),
                const SizedBox(height: 8),
                Wrap(spacing: 10, runSpacing: 10, children: [
                  _num('x0', cfg.rooms[i].x0, (v) => cfg.rooms[i].x0 = v),
                  _num('y0', cfg.rooms[i].y0, (v) => cfg.rooms[i].y0 = v),
                  _num('x1', cfg.rooms[i].x1, (v) => cfg.rooms[i].x1 = v),
                  _num('y1', cfg.rooms[i].y1, (v) => cfg.rooms[i].y1 = v),
                ]),
              ],
              const SizedBox(height: 8),
              TextButton.icon(
                icon: const Icon(Icons.add),
                label: const Text('Thêm phòng'),
                onPressed: () {
                  cfg.rooms.add(RoomRect('Phòng ${cfg.rooms.length + 1}', 0, 0, cfg.width / 2, cfg.height / 2));
                  _changed(rebuildFields: true);
                },
              ),
            ]),
            _section('Thuật toán',
                hint: 'n: hệ số suy hao (2 = không gian trống, 2.5–4 trong nhà). '
                    'Kalman Q lớn → bám nhanh; R lớn → mượt hơn nhưng trễ hơn.',
                [
                  Wrap(spacing: 10, runSpacing: 10, children: [
                    _num('Hệ số n', cfg.pathLossN, (v) => cfg.pathLossN = v, min: 1, max: 6),
                    _num('Kalman Q', cfg.kalmanQ, (v) => cfg.kalmanQ = v, reset: true, min: 0.001, max: 50),
                    _num('Kalman R', cfg.kalmanR, (v) => cfg.kalmanR = v, reset: true, min: 0.01, max: 200),
                    _num('Làm mượt', cfg.smoothing, (v) => cfg.smoothing = v, min: 0.05, max: 1),
                    _num('Timeout', cfg.timeoutS.toDouble(), (v) => cfg.timeoutS = v.round(), suffix: 's', min: 1, max: 60),
                    _num('KNN k', cfg.knnK.toDouble(), (v) => cfg.knnK = v.round(), min: 1, max: 10),
                  ]),
                ]),
            _section('Vân tay RSSI', [
              Row(children: [
                Expanded(child: Text('Đã ghi ${cfg.fingerprints.length} mẫu')),
                TextButton.icon(
                  icon: const Icon(Icons.delete_outline),
                  label: const Text('Xóa hết'),
                  onPressed: cfg.fingerprints.isEmpty
                      ? null
                      : () async {
                          final ok = await showDialog<bool>(
                            context: context,
                            builder: (ctx) => AlertDialog(
                              title: const Text('Xóa toàn bộ vân tay?'),
                              content: Text('${cfg.fingerprints.length} mẫu đã ghi sẽ bị xóa.'),
                              actions: [
                                TextButton(onPressed: () => Navigator.pop(ctx, false), child: const Text('Hủy')),
                                FilledButton(onPressed: () => Navigator.pop(ctx, true), child: const Text('Xóa')),
                              ],
                            ),
                          );
                          if (ok == true) {
                            cfg.fingerprints.clear();
                            _changed();
                          }
                        },
                ),
              ]),
            ]),
            TextButton.icon(
              icon: const Icon(Icons.restart_alt),
              label: const Text('Khôi phục mặc định (giữ tên beacon)'),
              onPressed: () {
                final names = cfg.beacons.map((b) => b.name).toList();
                final d = LocConfig.defaults(size: cfg.width);
                for (var i = 0; i < d.beacons.length && i < names.length; i++) {
                  d.beacons[i].name = names[i];
                }
                loc.cfg = d;
                _changed(rebuildFields: true, resetFilters: true);
              },
            ),
          ]),
        );
      },
    );
  }
}

String fmtNum(double v) => v == v.roundToDouble() ? v.toStringAsFixed(0) : v.toString();
