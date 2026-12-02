# CPLab Tracking - MQTT & Node-RED

Ressources de configuration et captures pour le TP **CPLab Tracking / WirelessIoT-LAB2** (Festo CP Lab 400).

## Contenu

- `mosquitto/mosquitto.conf` : configuration locale du broker Mosquitto avec MQTT TCP sur `1883` et MQTT over WebSockets sur `9001`.
- `node-red/cplab_mqtt_starter_flows.json` : flow Node-RED importable de démarrage, avec abonnements aux topics de vibration, états maintenance et compteurs de production, conversion JSON et Debug.
- `captures/node-red/` : captures authentiques des flows Node-RED réalisées pendant les essais.
- `captures/mosquitto/` : captures authentiques des tests réseau et MQTT.

## Architecture

- Tab5 -> Mosquitto : publication des données via MQTT TCP (`1883`).
- Node-RED -> Mosquitto : connexion locale à `localhost:1883`.
- Plateforme HTML -> Mosquitto : connexion MQTT via WebSocket (`9001`).
- Node-RED traite certains messages et peut publier des statistiques ou des commandes. La plateforme HTML s'abonne directement aux topics du broker.

## Installation Mosquitto

1. Installer Mosquitto sur le PC hôte.
2. Copier `mosquitto/mosquitto.conf` dans le dossier de configuration Mosquitto (adapter le chemin selon l'installation).
3. Redémarrer le service Mosquitto.
4. Autoriser les ports TCP `1883` et `9001` dans le pare-feu Windows sur le réseau local de TP.
5. Vérifier les ports avec PowerShell :

```powershell
netstat -ano | findstr ":1883"
netstat -ano | findstr ":9001"
```

Test publication :

```powershell
& "C:\Program Files (x86)\Mosquitto\mosquitto_pub.exe" -h localhost -p 1883 -t "cplab/test" -m "{`"message`":`"hello`"}"
```

Test abonnement (dans un autre terminal) :

```powershell
& "C:\Program Files (x86)\Mosquitto\mosquitto_sub.exe" -h localhost -p 1883 -t "cplab/#" -v
```

## Import Node-RED

1. Ouvrir l'éditeur Node-RED (généralement `http://localhost:1880`).
2. Menu ☰ -> Import.
3. Sélectionner `node-red/cplab_mqtt_starter_flows.json`.
4. Importer puis cliquer sur Deploy.
5. Ouvrir le panneau Debug pour visualiser les messages reçus.

Le broker du flow est configuré sur `localhost:1883`. Si Node-RED est installé sur une autre machine, remplacer `localhost` par l'adresse IP du PC hébergeant Mosquitto.

## Topics écoutés par le flow

| Topic | Usage |
|---|---|
| `cplab/maintenance/vibration` | Flux de compatibilité vibration de la Tab5 maintenance M1 |
| `cplab/maint/+/state` | États des machines de maintenance |
| `cplab/prod/+/count` | Compteurs des postes de production |
| `cplab/#` | Écoute globale de diagnostic (Debug désactivé par défaut pour éviter le bruit) |

## Important : statut du flow

**Le fichier Node-RED fourni est un flow de démarrage importable**, reconstitué à partir des topics documentés et des captures disponibles. Ce n'est pas un export exact du fichier `flows.json` de l'installation en cours : le fichier exporté réel de Node-RED n'était pas présent parmi les pièces jointes. Les captures montrent les essais réalisés, notamment réception MQTT, conversion JSON et Debug.

Avant de présenter ce dépôt comme version finale, importer le flow, vérifier les connexions et compléter les traitements spécifiques réellement utilisés.

## Sécurité

La configuration Mosquitto fournie autorise les connexions anonymes pour faciliter les essais sur un réseau local isolé. **Ne pas exposer les ports 1883 ou 9001 à Internet.** Pour un déploiement hors réseau de TP, configurer l'authentification (`password_file`), des ACL et TLS, puis désactiver `allow_anonymous`.

Ne jamais publier dans GitHub :
- mot de passe Wi-Fi ;
- identifiants MQTT ;
- adresses IP publiques ou informations réseau sensibles ;
- fichiers de configuration contenant des secrets.

## État des fichiers

Ce dépôt contient la configuration Mosquitto de base et un flow Node-RED de démarrage. Il ne contient pas le firmware complet des Tab5 ni le site HTML de supervision.
