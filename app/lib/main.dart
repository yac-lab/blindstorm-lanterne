import 'package:flutter/material.dart';
import 'package:flutter_localizations/flutter_localizations.dart';

import 'diagnostic_view.dart';
import 'display_state.dart';
import 'feed.dart';
import 'operator_panel.dart';
import 'operator_view.dart';
import 'order_banner.dart';
import 'source_panel.dart';
import 'status_line.dart';
import 'tactical.dart';

void main() => runApp(const BlindStorm());

class BlindStorm extends StatelessWidget {
  const BlindStorm({super.key});

  @override
  Widget build(BuildContext context) => MaterialApp(
    title: 'BlindStorm',
    localizationsDelegates: GlobalMaterialLocalizations.delegates,
    supportedLocales: const [Locale('fr')],
    debugShowCheckedModeBanner: false,
    theme: tacticalTheme(),
    home: const Console(),
  );
}

class Console extends StatefulWidget {
  const Console({this.feed, this.link, super.key});
  final BlindStormFeed? feed;

  /// Moniteur de liaison injectable (tests) ; créé par la console sinon.
  final LinkMonitor? link;

  @override
  State<Console> createState() => _ConsoleState();
}

class _ConsoleState extends State<Console> {
  late final BlindStormFeed feed;
  late final LinkMonitor link;
  final url = TextEditingController(text: BlindStormFeed.defaultUrl);

  /// Message en cours de saisie, gardé quand la messagerie est refermée.
  final draft = TextEditingController();

  /// Vue affichée. Flux et surveillance de liaison vivent ici, au-dessus des
  /// deux vues : en changer ne coupe et n’efface rien.
  bool _diagnostic = false;

  /// Bandeau d’une consigne du QG, une seule couche au-dessus des deux vues et
  /// de leurs panneaux.
  OverlayEntry? _banner;
  late final AppLifecycleListener _lifecycle;

  @override
  void initState() {
    super.initState();
    feed = widget.feed ?? BlindStormFeed();
    link = widget.link ?? LinkMonitor();
    feed.addListener(_syncLink);
    _syncLink();
    _lifecycle = AppLifecycleListener(
      onShow: () => feed.setAppShown(true),
      onHide: () => feed.setAppShown(false),
    );
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (!mounted) return;
      final banner = OverlayEntry(builder: (_) => OrderBanner(feed: feed));
      Overlay.of(context).insert(_banner = banner);
    });
    feed.start();
  }

  /// Station connectée ou Sonde USB ouverte : même surveillance LIVE/SILENCE.
  void _syncLink() =>
      link.update(feed.reading, live: feed.liveSource, source: _source);

  /// Identité de la source affichée : une coupure ne la change pas, un autre
  /// choix ou une nouvelle connexion, si.
  Object? get _source => switch (feed.sourceState) {
    SourceState.none || SourceState.connecting => null,
    _ => (feed.probeSelected, feed.replaying),
  };

  String get _sourceLabel => feed.probeSelected
      ? 'Sonde USB'
      : feed.stationSelected
      ? (feed.replaying ? 'Station · rejeu' : 'Station')
      : feed.demoActive
      ? 'Démo'
      : 'Source';

  @override
  void dispose() {
    feed.removeListener(_syncLink);
    _lifecycle.dispose();
    _banner
      ?..remove()
      ..dispose();
    if (widget.link == null) link.dispose();
    if (widget.feed == null) feed.dispose();
    url.dispose();
    draft.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => PopScope(
    // Retour Android depuis le Diagnostic : Vue Opérateur, pas la fermeture
    // de l’application, qui couperait le flux.
    canPop: !_diagnostic,
    onPopInvokedWithResult: (didPop, _) {
      if (!didPop) setState(() => _diagnostic = false);
    },
    child: Scaffold(
      body: SafeArea(
        child: ListenableBuilder(
          listenable: Listenable.merge([feed, link]),
          builder: (context, _) => LayoutBuilder(
            builder: (context, constraints) => _page(constraints.maxWidth),
          ),
        ),
      ),
    ),
  );

  /// Barre et ligne d’état toujours visibles ; la vue choisie défile dessous si
  /// la place manque.
  Widget _page(double width) {
    final wide = width >= 740;
    final large = width >= 1100;
    final edge = wide ? 16.0 : 8.0;
    Widget framed(Widget child) => Padding(
      padding: EdgeInsets.symmetric(horizontal: wide ? 28 : 12),
      child: Center(
        heightFactor: 1,
        child: ConstrainedBox(
          constraints: const BoxConstraints(maxWidth: 1180),
          child: child,
        ),
      ),
    );
    return Column(
      children: [
        SizedBox(height: edge),
        framed(_bar(wide)),
        SizedBox(height: wide ? 12 : 6),
        framed(StatusLine(feed: feed, link: link, full: large)),
        Expanded(
          child: SingleChildScrollView(
            key: ValueKey(_diagnostic),
            padding: EdgeInsets.only(top: edge, bottom: edge),
            child: framed(
              _diagnostic
                  ? DiagnosticView(
                      feed: feed,
                      link: link,
                      wide: wide,
                      journal: !large,
                    )
                  : OperatorView(
                      feed: feed,
                      link: link,
                      wide: wide,
                      scale: large ? 1.25 : 1,
                      onHistory: () => _open(
                        'Historique des alertes',
                        () => AlertJournal(feed: feed),
                      ),
                      onMessages: () => _open(
                        'Messagerie',
                        () => feed.probeSelected
                            ? OperatorComposer(feed: feed, draft: draft)
                            : FieldMessagesPanel(feed: feed, draft: draft),
                      ),
                    ),
            ),
          ),
        ),
      ],
    );
  }

  /// Marque, bascule entre les deux vues et choix de la source.
  Widget _bar(bool wide) {
    // Texte agrandi : la bascule prend sa propre rangée.
    final enlarged = MediaQuery.textScalerOf(context).scale(10) > 11;
    final source = Align(
      alignment: Alignment.centerRight,
      child: _sourceButton(),
    );
    if (wide && !enlarged) {
      return Row(
        children: [
          _brand(),
          const SizedBox(width: 28),
          _switch(),
          const SizedBox(width: 16),
          Expanded(child: source),
        ],
      );
    }
    const logo = CustomPaint(size: Size(30, 30), painter: LogoPainter());
    final mark = Semantics(
      label: 'Logo BlindStorm · Lanterne et radar',
      image: true,
      child: logo,
    );
    if (enlarged) {
      return Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Row(
            children: [
              mark,
              const SizedBox(width: 8),
              Expanded(child: source),
            ],
          ),
          const SizedBox(height: 6),
          _switch(),
        ],
      );
    }
    return Row(
      children: [
        mark,
        const SizedBox(width: 8),
        _switch(),
        const SizedBox(width: 8),
        Expanded(child: source),
      ],
    );
  }

  Widget _brand() => Row(
    mainAxisSize: MainAxisSize.min,
    children: [
      Semantics(
        label: 'Logo BlindStorm · Lanterne et radar',
        image: true,
        child: const CustomPaint(size: Size(44, 44), painter: LogoPainter()),
      ),
      const SizedBox(width: 12),
      const Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Text(
            'BlindStorm',
            style: TextStyle(fontSize: 23, fontWeight: FontWeight.w700),
          ),
          Text(
            'POSTE DE COMMANDEMENT',
            style: TextStyle(fontSize: 10, color: muted, letterSpacing: 1.3),
          ),
        ],
      ),
    ],
  );

  /// Bascule permanente. En Diagnostic, un point rouge sur « Opérateur » signale
  /// une alerte à l’écran de l’autre vue.
  Widget _switch() {
    final alert = _diagnostic && link.decision.verdict == Verdict.alert;
    // Marge comprise dans le libellé : le point rouge se place à côté du texte.
    const margin = EdgeInsets.symmetric(horizontal: 8);
    return SegmentedButton<bool>(
      showSelectedIcon: false,
      style: SegmentedButton.styleFrom(
        backgroundColor: background,
        foregroundColor: muted,
        selectedBackgroundColor: cyan.withValues(alpha: .16),
        selectedForegroundColor: cyan,
        side: const BorderSide(color: border),
        padding: const EdgeInsets.symmetric(horizontal: 2),
        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(8)),
        textStyle: const TextStyle(
          fontFamily: 'NotoSans',
          fontSize: 13,
          fontWeight: FontWeight.w600,
        ),
      ),
      segments: [
        ButtonSegment(
          value: false,
          label: Badge(
            isLabelVisible: alert,
            backgroundColor: alertRed,
            smallSize: 8,
            child: Padding(
              padding: margin,
              child: Text(
                'Opérateur',
                semanticsLabel: alert ? 'Opérateur, alerte confirmée' : null,
              ),
            ),
          ),
        ),
        const ButtonSegment(
          value: true,
          label: Padding(padding: margin, child: Text('Diagnostic')),
        ),
      ],
      selected: {_diagnostic},
      onSelectionChanged: (choice) =>
          setState(() => _diagnostic = choice.single),
    );
  }

  Widget _sourceButton() => Tooltip(
    message: 'Choisir la source',
    child: OutlinedButton(
      key: const ValueKey('source'),
      onPressed: () =>
          _open('Source & connexion', () => SourcePanel(feed: feed, url: url)),
      style: OutlinedButton.styleFrom(
        padding: const EdgeInsets.symmetric(horizontal: 8),
        side: BorderSide(
          color: feed.sourceState == SourceState.none ? cyan : border,
        ),
      ),
      child: FittedBox(
        fit: BoxFit.scaleDown,
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            Text(_sourceLabel, style: const TextStyle(fontSize: 13)),
            const SizedBox(width: 2),
            const Icon(Icons.expand_more, size: 18),
          ],
        ),
      ),
    ),
  );

  /// Panneau ouvert par-dessus la vue (source, historique, messagerie), sur le
  /// même flux : il se met à jour et n’occupe aucune place une fois fermé.
  Future<void> _open(String title, Widget Function() content) =>
      showDialog<void>(
        context: context,
        builder: (context) => ListenableBuilder(
          listenable: Listenable.merge([feed, link]),
          builder: (context, _) => Dialog(
            alignment: Alignment.topCenter,
            insetPadding: const EdgeInsets.all(12),
            backgroundColor: background,
            shape: RoundedRectangleBorder(
              side: const BorderSide(color: border),
              borderRadius: BorderRadius.circular(8),
            ),
            child: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 620),
              child: Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  Padding(
                    padding: const EdgeInsets.fromLTRB(18, 4, 4, 4),
                    child: Row(
                      children: [
                        Expanded(child: SectionTitle(title)),
                        if (link.decision.verdict == Verdict.alert)
                          const StatusBadge(
                            'ALERTE CONFIRMÉE',
                            color: alertRed,
                          ),
                        IconButton(
                          tooltip: 'Fermer',
                          onPressed: () => Navigator.pop(context),
                          icon: const Icon(Icons.close),
                        ),
                      ],
                    ),
                  ),
                  Flexible(
                    child: SingleChildScrollView(
                      padding: const EdgeInsets.fromLTRB(8, 0, 8, 8),
                      child: content(),
                    ),
                  ),
                ],
              ),
            ),
          ),
        ),
      );
}
