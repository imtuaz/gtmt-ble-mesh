// capture_dialog.dart - Hop thoai hien tien do khi dang thu mau RSSI.
import 'package:flutter/material.dart';

import 'locator.dart';

/// Chay [job] (co goi locator.capture) va hien hop thoai tien do cho toi khi xong.
Future<T?> runWithCaptureDialog<T>(
  BuildContext context,
  Locator loc,
  String title,
  String hint,
  Future<T?> Function() job,
) async {
  final nav = Navigator.of(context);
  showDialog<void>(
    context: context,
    barrierDismissible: false,
    builder: (_) => AlertDialog(
      title: Text(title),
      content: AnimatedBuilder(
        animation: loc,
        builder: (_, __) => Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.start, children: [
          Text(hint),
          const SizedBox(height: 16),
          LinearProgressIndicator(value: loc.captureProgress),
          const SizedBox(height: 6),
          Text('${(loc.captureProgress * 100).round()}%'),
        ]),
      ),
    ),
  );
  try {
    return await job();
  } finally {
    nav.pop();
  }
}
