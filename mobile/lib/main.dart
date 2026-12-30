// SPDX-License-Identifier: GPL-2.0-or-later
import 'package:flutter/material.dart';
import 'package:flutter/semantics.dart';
import 'package:flutter_localizations/flutter_localizations.dart';

import 'desktop.dart';
import 'library.dart';
import 'runtime.dart';

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  runApp(Neo98App(model: RuntimeModel(ChannelPort())));
}

class Neo98App extends StatefulWidget {
  const Neo98App({super.key, required this.model});
  final RuntimeModel model;
  @override
  State<Neo98App> createState() => _Neo98AppState();
}

class _Neo98AppState extends State<Neo98App> {
  SemanticsHandle? handle;
  @override
  void initState() {
    super.initState();
    widget.model.initialize().then((_) {
      if (mounted && widget.model.inspect) {
        handle = SemanticsBinding.instance.ensureSemantics();
      }
    });
  }

  @override
  void dispose() {
    handle?.dispose();
    widget.model.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    const ink = Color(0xff133640);
    final colors = ColorScheme.fromSeed(seedColor: const Color(0xff006f69))
        .copyWith(primary: const Color(0xff006b65), onSurface: ink);
    final theme = ThemeData(useMaterial3: true, colorScheme: colors);
    final model = widget.model;
    return MaterialApp(
      debugShowCheckedModeBanner: false,
      title: 'Neo98',
      locale: const Locale('zh', 'CN'),
      supportedLocales: const [Locale('zh', 'CN')],
      localizationsDelegates: GlobalMaterialLocalizations.delegates,
      theme: theme.copyWith(
        scaffoldBackgroundColor: const Color(0xfff2f5f5),
        textTheme: theme.textTheme.apply(displayColor: ink, bodyColor: ink),
        filledButtonTheme: FilledButtonThemeData(
            style: FilledButton.styleFrom(
          minimumSize: const Size(48, 48),
          shape:
              RoundedRectangleBorder(borderRadius: BorderRadius.circular(13)),
        )),
      ),
      builder: (context, navigator) {
        // The status bar is hidden. In portrait, don't reserve its entire
        // former row for a camera cutout or block taps in the guest there.
        if (MediaQuery.orientationOf(context) == Orientation.portrait) {
          return MediaQuery.removePadding(
              context: context, removeTop: true, child: navigator!);
        }
        // In landscape iPadOS can send Flutter a second tap at (0, 0)
        // after a toolbar tap. Keep the status bar outside the dismiss
        // barrier of newly opened sheets. Taps in the app still dismiss.
        final top = MediaQuery.paddingOf(context).top;
        if (top == 0 || Theme.of(context).platform != TargetPlatform.iOS) {
          return navigator!;
        }
        return Stack(fit: StackFit.expand, children: [
          navigator!,
          Positioned(
              top: 0,
              left: 0,
              right: 0,
              height: top,
              child: const AbsorbPointer()),
        ]);
      },
      home: ListenableBuilder(
          listenable: model,
          builder: (context, _) {
            final portrait =
                MediaQuery.orientationOf(context) == Orientation.portrait;
            final window = MediaQuery.sizeOf(context);
            if (!model.desktop) {
              WidgetsBinding.instance.addPostFrameCallback((_) {
                if (!model.desktop) model.orient(portrait, window);
              });
            }
            if (!model.loaded) {
              return const Scaffold(
                  body: Center(child: CircularProgressIndicator()));
            }
            final page =
                model.desktop ? Desktop(model: model) : Library(model: model);
            // Finishing the root Activity tears down the guest, even if
            // Android keeps the process alive. Leave routes above it (e.g.
            // dialogs) alone and allow normal Back again after shutdown.
            if (Theme.of(context).platform != TargetPlatform.android) {
              return page;
            }
            return PopScope<void>(
              canPop: !model.busy &&
                  (model.active.isEmpty || model.stopped.isNotEmpty),
              child: page,
            );
          }),
    );
  }
}
