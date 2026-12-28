# Comment ça marche, simplement ?

BlindStorm s'appuie sur deux boîtiers. La **Sonde** se place sur le terrain. La **Passerelle** reçoit ses messages au poste de commandement, où un ordinateur les présente aux secouristes.

```mermaid
flowchart LR
    A[Zone à examiner] --> B[Sonde sur le terrain]
    B -->|Message par radio| C[Boîtier au poste de commandement]
    C --> D[Écran des secouristes]
    B -->|Câble| E[Téléphone sur le terrain]
```

## Les « sens » de la Sonde

- **Sentir un mouvement ou une présence.** Son détecteur de mouvement envoie des ondes et observe ce qui lui revient. La Sonde peut parfois en tirer une distance approximative. Elle ne forme aucune image de la personne.
- **Entendre des coups dans le support.** Un petit disque sensible aux vibrations, posé contre la structure avec le boîtier, réagit aux chocs. Il joue un rôle proche d'un micro à vibrations. Une machine ou une manipulation peut aussi faire vibrer le support.
- **Savoir si elle bouge elle-même.** Un capteur d'équilibre repère les secousses du boîtier. La Sonde peut alors écarter des observations pendant qu'on la déplace.
- **Écouter les signaux alentour.** La Sonde peut compter certains appareils qui émettent des signaux Bluetooth. Sur demande, elle peut aussi écouter des signaux Wi-Fi. Elle ne se connecte pas aux téléphones, ne lit pas leurs conversations et n'envoie au poste de commandement que des nombres et des indications de force du signal, sans noms de réseau ni adresses d'appareils. Ce comptage ne permet pas d'identifier ou de localiser une victime.

## Faire parvenir une alerte

La Sonde envoie de courts messages à la Passerelle par une liaison radio comparable, dans son principe, à celle d'un talkie-walkie. La Passerelle les transmet à l'ordinateur du poste de commandement. L'écran rassemble les observations et les alertes. La portée réelle de cette liaison dépend du lieu et des obstacles. Le poste de commandement peut aussi envoyer de courts messages vers la Sonde. Ils s'affichent en haut de l'écran du téléphone, qui vibre.

## Sur le terrain

Un téléphone Android peut être branché directement à la Sonde par câble pour voir ses observations sans passer par le poste de commandement. Sur cet écran, l'opérateur peut demander que la Sonde cesse temporairement de tenir compte d'un capteur gêné, par exemple lorsque des vibrations perturbent l'écoute. Le capteur reste branché et alimenté. Les échanges de courts messages avec le poste de commandement passent par la radio, mais leur réception n'est pas encore confirmée automatiquement. Les alertes vocales en créole haïtien utilisent des enregistrements inclus dans l'application.

Lors d'une recherche de signaux Bluetooth et Wi-Fi demandée par l'opérateur, la Sonde met temporairement en pause sa radio vers le poste de commandement et l'analyse habituelle du mouvement et des vibrations. Un message envoyé par le poste de commandement pendant cette pause est perdu. L'opérateur doit en tenir compte avant de lancer cette recherche.

[Comprendre le projet en deux minutes](01-c-est-quoi-blindstorm.md) · [Voir la démo et les questions fréquentes](03-voir-la-demo-et-questions-frequentes.md)
