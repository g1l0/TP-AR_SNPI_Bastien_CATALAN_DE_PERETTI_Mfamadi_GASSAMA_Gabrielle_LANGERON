// ======================== CPLab_Maint - configuration ========================
// One firmware for the 4 maintenance Tab5. Change MACHINE_NUM per Tab5.
//
// Vibration sensor: DFRobot Digital Vibration Sensor V2 (DFR0027 / SEN0433).
//   - Coil sensor, DIGITAL output, adjustable sensitivity (potentiometer).
//   - Output is NORMALLY HIGH and goes LOW on each vibration impact (1 pulse).
//   - The MORE the machine vibrates, the MORE pulses per second (pulses closer
//     together). We therefore read the PULSE RATE to grade the severity.
#pragma once

// === ALIGNEMENT apprenti (test_capteur.ino) =================================
// Le sketch de test de l'apprenti utilisait son propre reseau et son broker.
// On reprend SON adresse de broker et on garde les SSID/mot de passe en
// remplissables (il avait mis "?????"). Mets ici le WiFi reel du LAB.
#define WIFI_SSID     "Gabrielle"          // <- apprenti : a renseigner
#define WIFI_PASS     "/abcdef\\"          // <- apprenti : a renseigner
#define BROKER_HOST   "10.16.185.41"    //[ALIGNEMENT] IP broker de l'apprenti (etait 192.168.1.10)
#define BROKER_PORT   1883
#define MQTT_USER     ""
#define MQTT_PASS     ""
#define TOPIC_ROOT    "cplab"

// === ALIGNEMENT apprenti : topic/format de compatibilite ====================
// L'apprenti publiait, toutes les secondes et en "retained", un message simple :
//     topic   : cplab/maintenance/vibration
//     payload : {"etat":<0|1>,"declenchements":<total>}
// On CONSERVE exactement ce topic et ce format EN PLUS de notre publication
// riche cplab/maint/mN/state, pour que son flux Node-RED / abonne continue de
// fonctionner sans rien changer de son cote. Mettre COMPAT_ENABLE 0 pour le
// desactiver une fois que tout est bascule sur le format complet.
#define COMPAT_ENABLE    1
#define COMPAT_TOPIC     "cplab/maintenance/vibration"
#define COMPAT_PERIOD_MS 1000          // l'apprenti publiait 1x/seconde
// ===========================================================================

#define MACHINE_NUM   1                 // 1..4
#define MACHINE_NAME  "Convoyeur poste 1"

// --- Wiring (3.3 V logic only on the Tab5!) ----------------------------------
// DFRobot V2 is a 5-15 V module whose DO swings to its supply rail. Powered at
// 5 V its DO reaches 5 V -> use a divider on DO (see README "Wiring", e.g.
// 10 k / 18 k -> 3.2 V). Powered at 3.3 V (within tolerance on many units) DO
// stays at 3.3 V and can be wired straight to the pin.
#define VIB_PIN          53            // Grove Port A signal (DO of the sensor)
#define VIB_ACTIVE_LOW   true          // DFRobot V2: LOW = vibration -> count FALLING edges

// --- Pulse acquisition -------------------------------------------------------
#define MIN_PULSE_GAP_MS 3             // ignore edges closer than this (contact chatter)
#define TICK_MS          200           // aggregation window (5 ticks/s)
#define RATE_SMOOTH      0.35f         // EMA factor on the pulses/s (0..1, higher = faster)
#define HIST_TICKS       60            // gauge history length (60 ticks = 12 s at 200 ms)

// --- Severity thresholds, in PULSES PER SECOND -------------------------------
// Defaults are a starting point. Use "Apprendre normal" (10 s on a correctly
// running machine) to recompute RUN and derive WARN/CRIT automatically.
#define RATE_OFF_DEFAULT   1.0f        // below this = no vibration (idle / stopped)
#define RATE_RUN_DEFAULT   8.0f        // typical steady running level
#define RATE_WARN_DEFAULT  16.0f       // elevated - watch it
#define RATE_CRIT_DEFAULT  26.0f       // dense pulses - critical

// --- Timing of the state machine (seconds) -----------------------------------
#define SUSTAIN_S        3             // vibration must last this long to count as steady
                                       // (shorter bursts = startup/shutdown TRANSITION)
#define OFF_CONFIRM_S    3             // silence this long -> OFF
#define WARN_CONFIRM_S   3             // elevated this long -> WARNING
#define CRIT_CONFIRM_S   3             // dense this long -> CRITICAL (= fault)
#define CV_WARN          0.60f         // irregularity (std/mean of rate) above -> at least WARNING
