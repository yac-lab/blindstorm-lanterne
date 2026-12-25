import 'dart:collection';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

/// Contrat commun du firmware, de la Station et de l’app.
final protocol =
    jsonDecode(
          File('../contract/protocol.json').readAsStringSync(),
          reviver: (_, value) =>
              value is Map<String, dynamic> ? ContractData(value) : value,
        )
        as ContractData;

/// Objet du contrat. Lire une clé qu’il n’a pas est une erreur : un champ
/// renommé d’un seul côté ne passe donc jamais pour un simple `null`.
class ContractData extends MapView<String, dynamic> {
  const ContractData(super.map);

  @override
  dynamic operator [](Object? key) => containsKey(key)
      ? super[key]
      : throw StateError('« $key » absent du contrat');
}

/// Octets écrits en hexadécimal dans le contrat.
Uint8List hexBytes(String hex) => Uint8List.fromList([
  for (var i = 0; i < hex.length; i += 2)
    int.parse(hex.substring(i, i + 2), radix: 16),
]);
