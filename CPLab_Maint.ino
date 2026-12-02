// ============================================================================
//  VERSION FUSIONNEE  (programme complet + votre sketch)
//  Base : CPLab_Maint (acquisition par densite d'impulsions, 5 phases).
//  Fusion avec test_capteur.ino de l'apprenti. Tous les points d'alignement
//  sont marques par un commentaire "=== ALIGNEMENT apprenti ... ===" :
//    1) config.h : adresse du broker = 10.33.189.196 (la sienne)
//    2) config.h : topic + format compat  cplab/maintenance/vibration
//                  {"etat":..,"declenchements":..} retained, 1x/s
//    3) compteur cumulatif g_total (= son nbDeclenchements), compte sur ISR
//    4) console serie 115200 + log au format "GPIO53=.. Nb=.. MQTT -> .."
//    5) total de declenchements affiche sur l'ecran de la Tab5
//    6) sa connexion WiFi/MQTT manuelle -> geree par la couche commune cp::
//  Necessite cplab_common.h (inchange) dans le meme dossier.
// ============================================================================
//  CPLab_Maint  -  Tab5 maintenance node (M1..M4)
//  DFRobot Digital Vibration Sensor V2 (DFR0027 / SEN0433)
//
//  ACQUISITION BY PULSE DENSITY
//  The sensor emits one LOW pulse per vibration impact. We count pulses with an
//  interrupt and, every TICK_MS, compute the pulse RATE (pulses/s). The denser
//  the pulses (the closer together), the stronger the vibration:
//
//      rate ~ 0 .................... machine stopped / idle        -> OFF
//      a short burst, not sustained  startup ramp or shutdown      -> TRANSITION
//      steady moderate rate .......  normal running                -> RUN
//      elevated rate (sustained) ..  something is starting to go    -> WARNING
//      dense rate (sustained) .....  impacts very close together    -> CRITICAL (fault)
//
//  A high rate is only called CRITICAL if it LASTS (>= CRIT_CONFIRM_S); a brief
//  dense burst that dies within SUSTAIN_S is read as a start/stop TRANSITION,
//  not a fault. "Apprendre normal" learns the running rate and sets the bands.
//
//  Publishes   cplab/maint/mN/state  (retained) - compatible with the old format:
//     state ∈ {OFF, RUN, ABNORMAL}   (ABNORMAL only on CRITICAL -> Node-RED counts it)
//     + phase, severity (0..100), rate (pulses/s), active_s, cv, reason, sim
//  Listens     cplab/maint/mN/stats
//  Remote      cplab/cmd/maint-mN/action {"cmd":"learn"|"thresholds"|"sim_fault"|"sim_stop"|"sim_end"}
// ============================================================================
#include "cplab_common.h"

// Declared before the first function (Arduino inserts auto-prototypes there)
enum Phase { P_OFF, P_TRANS, P_RUN, P_WARN, P_CRIT };

const String KEY = "m" + String(MACHINE_NUM);
const String DEV = "maint-" + KEY;

// ---------------------------------------------------------------- pulse ISR -
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t g_pulses = 0;        // pulses since last tick
volatile uint32_t g_lastUs = 0;        // last accepted edge (us), for debounce
// === ALIGNEMENT apprenti : compteur cumulatif de declenchements =============
// L'apprenti comptait "nbDeclenchements" = nombre total de fronts descendants
// depuis le demarrage, et l'affichait / le publiait. On garde ce compteur.
// Difference : l'apprenti lisait le front dans loop() (digitalRead + ancienEtat);
// ici on compte sur INTERRUPTION (front descendant) avec un anti-rebond
// MIN_PULSE_GAP_MS. Memes fronts comptes, mais sans rater d'impulsion et sans
// compter les rebonds de contact.
volatile uint32_t g_total = 0;         // = nbDeclenchements (cumul depuis le boot)
void IRAM_ATTR vibISR() {
  uint32_t now = micros();
  portENTER_CRITICAL_ISR(&mux);
  if (now - g_lastUs >= (uint32_t)MIN_PULSE_GAP_MS * 1000UL) { g_lastUs = now; g_pulses++; g_total++; }
  portEXIT_CRITICAL_ISR(&mux);
}

// ---------------------------------------------------------------- state ----
const char* PH_CODE[5] = {"OFF", "TRANSITION", "RUN", "WARNING", "CRITICAL"};
const char* PH_FR[5]   = {"ARRET", "TRANSITION", "EN MARCHE", "VIBRATIONS ELEVEES", "CRITIQUE"};
uint16_t PH_COL(Phase p) {
  switch (p) { case P_OFF: return ui::GREY; case P_TRANS: return ui::BLUE;
    case P_RUN: return ui::GREEN; case P_WARN: return ui::AMBER; default: return ui::RED; }
}

Phase phase = P_OFF;
uint32_t phaseSince = 0;               // ms
float rate = 0, rateEMA = 0;           // pulses/s
float rateHist[HIST_TICKS] = {0};
int   histI = 0;
float cv = 0;                          // irregularity over the recent window
int   severity = 0;                    // 0..100
String reason = "";

// learnable bands (pulses/s)
float rOff = RATE_OFF_DEFAULT, rRun = RATE_RUN_DEFAULT, rWarn = RATE_WARN_DEFAULT, rCrit = RATE_CRIT_DEFAULT;

// timers (in ticks)
uint32_t activeTicks = 0;              // consecutive ticks with vibration present
uint32_t silentTicks = 0;             // consecutive ticks with no vibration
uint32_t gradeTicks = 0;              // consecutive ticks at the current candidate grade
int lastGrade = -1;

// learning / simulation
int learnLeft = 0; float learnSum = 0; int learnN = 0;
int simMode = 0; uint32_t simUntil = 0;        // 1 = fault (dense), 2 = stop (silent)
uint32_t abnBoot = 0;                            // CRITICAL episodes since boot

// stats from Node-RED
int bDay = -1, bWeek = -1; float mtbf = -1, mttr = -1;
String prevDate, prevTask, curDate, curTask;

Preferences prefs;
uint32_t lastPub = 0, lastTick = 0;
const int TICKS_PER_S = 1000 / TICK_MS;

// ---------- intensity grade from the smoothed rate (0=off..4=critical) ----
int gradeOf(float r) {
  if (r < rOff)  return 0;             // no vibration
  if (r < rRun)  return 1;             // low / ramping
  if (r < rWarn) return 2;             // normal running band
  if (r < rCrit) return 3;             // elevated
  return 4;                            // dense -> critical
}
int severityOf(float r) {
  // piecewise 0..100 across the bands, clamped
  float s;
  if (r <= rOff) s = 0;
  else if (r < rRun)  s = 10 + 25 * (r - rOff) / fmaxf(0.1f, rRun - rOff);     // 10..35
  else if (r < rWarn) s = 35 + 25 * (r - rRun) / fmaxf(0.1f, rWarn - rRun);    // 35..60
  else if (r < rCrit) s = 60 + 25 * (r - rWarn) / fmaxf(0.1f, rCrit - rWarn);  // 60..85
  else                s = 85 + 15 * (r - rCrit) / fmaxf(0.1f, rCrit);          // 85..100
  return (int)constrain(s, 0, 100);
}

void setPhase(Phase p, const String& why) {
  if (p == phase) { reason = why; return; }
  phase = p; phaseSince = millis(); reason = why;
  if (p == P_CRIT) { abnBoot++; M5.Speaker.tone(2600, 300); }
  // publish immediately on any phase change
  lastPub = 0;
}

// map the rich phase to the compatible {OFF,RUN,ABNORMAL} state
const char* stateCode() {
  if (phase == P_OFF) return "OFF";
  if (phase == P_CRIT) return "ABNORMAL";
  return "RUN";                         // TRANSITION, RUN, WARNING are not faults
}

void publishState() {
  JsonDocument d;
  d["m"] = MACHINE_NUM; d["id"] = KEY; d["name"] = MACHINE_NAME;
  d["state"] = stateCode();             // compatibility (Node-RED counts ABNORMAL)
  d["phase"] = PH_CODE[phase];          // rich status
  d["severity"] = severity;             // 0..100
  d["rate"] = roundf(rateEMA * 10) / 10.0f;  // pulses/s
  d["cv"] = roundf(cv * 100) / 100.0f;
  d["reason"] = reason;
  d["active_s"] = activeTicks / TICKS_PER_S;
  d["since_s"] = (millis() - phaseSince) / 1000;
  d["r_run"] = rRun; d["r_warn"] = rWarn; d["r_crit"] = rCrit;
  d["abn_boot"] = abnBoot;
  d["sim"] = simMode != 0;
  cp::publishJson("maint/" + KEY + "/state", d, true);
  lastPub = millis();
}

// === ALIGNEMENT apprenti : publication au format de son sketch de test =======
// Reproduit a l'identique le message de l'apprenti, en plus de l'etat riche :
//     topic   : cplab/maintenance/vibration   (COMPAT_TOPIC)
//     payload : {"etat":<digitalRead>,"declenchements":<cumul>}   retained
// 'etat' = niveau instantane de la broche (comme son digitalRead : 0 = DECLENCHE
// car capteur actif a l'etat bas). On publie via cp::mqtt (client PubSub commun).
uint32_t compatLast = 0;
void publishCompat() {
#if COMPAT_ENABLE
  if (!cp::mqtt.connected()) return;
  uint32_t total;
  portENTER_CRITICAL(&mux); total = g_total; portEXIT_CRITICAL(&mux);
  int etat = digitalRead(VIB_PIN);
  char payload[96];
  snprintf(payload, sizeof payload, "{\"etat\":%d,\"declenchements\":%lu}", etat, (unsigned long)total);
  cp::mqtt.publish(COMPAT_TOPIC, payload, true);          // retained, comme l'apprenti
  // --- debug serie dans le style de l'apprenti ---
  Serial.print("GPIO"); Serial.print(VIB_PIN);
  Serial.print("="); Serial.print(etat);
  Serial.print("  Nb="); Serial.print(total);
  Serial.print("  rate="); Serial.print(rateEMA, 1);
  Serial.print("  phase="); Serial.print(PH_CODE[phase]);
  Serial.print("  MQTT -> "); Serial.println(payload);
  compatLast = millis();
#endif
}

// ---------------------------------------------------------------- the tick -
void tick() {                           // called every TICK_MS
  uint32_t c;
  portENTER_CRITICAL(&mux); c = g_pulses; g_pulses = 0; portEXIT_CRITICAL(&mux);

  rate = c * (1000.0f / TICK_MS);       // pulses/s this window

  // simulation overrides the measurement (for training)
  if (simMode && millis() > simUntil) { simMode = 0; }
  if (simMode == 1) rate = rCrit * 1.5f + (random(0, 40) / 10.0f);   // dense
  if (simMode == 2) rate = 0;                                        // silent

  rateEMA += RATE_SMOOTH * (rate - rateEMA);
  rateHist[histI] = rateEMA; histI = (histI + 1) % HIST_TICKS;

  // irregularity (std/mean) over the last ~2 s
  int W = min(HIST_TICKS, 10); float m = 0, v = 0;
  for (int i = 1; i <= W; i++) m += rateHist[(histI - i + HIST_TICKS) % HIST_TICKS];
  m /= W;
  for (int i = 1; i <= W; i++) { float dd = rateHist[(histI - i + HIST_TICKS) % HIST_TICKS] - m; v += dd * dd; }
  cv = m > 0.5f ? sqrtf(v / W) / m : 0;

  severity = severityOf(rateEMA);

  // learning: average the running rate over ~10 s
  if (learnLeft > 0) {
    learnSum += rateEMA; learnN++;
    if (--learnLeft == 0 && learnN) {
      rRun = fmaxf(2.0f, learnSum / learnN);
      rOff = fmaxf(0.5f, 0.2f * rRun);
      rWarn = 1.6f * rRun;
      rCrit = 2.4f * rRun;
      prefs.putFloat("rRun", rRun); prefs.putFloat("rOff", rOff);
      prefs.putFloat("rWarn", rWarn); prefs.putFloat("rCrit", rCrit);
      cp::requestRedraw = true;
    }
  }

  // ---- phase state machine ----
  bool active = rateEMA >= rOff;
  if (active) { activeTicks++; silentTicks = 0; } else { silentTicks++; activeTicks = 0; }

  int g = gradeOf(rateEMA);
  if (g == lastGrade) gradeTicks++; else { lastGrade = g; gradeTicks = 1; }
  uint32_t gS = gradeTicks / TICKS_PER_S;        // seconds held at this grade

  if (!active) {
    if (silentTicks >= (uint32_t)OFF_CONFIRM_S * TICKS_PER_S) setPhase(P_OFF, "");
    else if (phase == P_RUN || phase == P_WARN || phase == P_CRIT) setPhase(P_TRANS, "Arret en cours");
    return;
  }

  // vibration present
  if (activeTicks < (uint32_t)SUSTAIN_S * TICKS_PER_S) {
    // not sustained yet -> startup ramp or a short burst
    setPhase(P_TRANS, "Demarrage / transition");
    return;
  }

  // sustained vibration: grade it, with confirmation delays
  if (g >= 4 && gS >= (uint32_t)CRIT_CONFIRM_S)      setPhase(P_CRIT, "Vibrations critiques (impacts rapproches)");
  else if (g == 3 && gS >= (uint32_t)WARN_CONFIRM_S) setPhase(P_WARN, "Vibrations elevees - surveillance");
  else if (cv > CV_WARN && gS >= (uint32_t)WARN_CONFIRM_S && g >= 2)
                                                     setPhase(P_WARN, "Vibrations irregulieres");
  else if (g <= 2)                                   setPhase(P_RUN, "");
  // (grade 3/4 not yet confirmed stays in the current phase until it is)
}

// ---------------------------------------------------------------- MQTT -----
void onMsg(const String& t, const String& p) {
  if (t != cp::topic("maint/" + KEY + "/stats")) return;
  JsonDocument d; if (deserializeJson(d, p)) return;
  bDay = d["day"] | -1; bWeek = d["week"] | -1;
  mtbf = d["mtbf_h"].isNull() ? -1 : d["mtbf_h"].as<float>();
  mttr = d["mttr_min"].isNull() ? -1 : d["mttr_min"].as<float>();
  prevDate = (const char*)(d["next_prev"]["date"] | "");
  prevTask = (const char*)(d["next_prev"]["task"] | "");
  curDate  = (const char*)(d["next_cur"]["date"] | "");
  curTask  = (const char*)(d["next_cur"]["task"] | "");
}
void onSub() { cp::subscribe("maint/" + KEY + "/stats"); publishState(); }
void onAct(JsonDocument& d) {
  String c = d["cmd"] | "";
  if (c == "learn") { learnLeft = 10 * TICKS_PER_S; learnSum = 0; learnN = 0; }
  else if (c == "thresholds") {
    rRun = d["run"] | rRun; rWarn = d["warn"] | rWarn; rCrit = d["crit"] | rCrit; rOff = d["off"] | rOff;
    prefs.putFloat("rRun", rRun); prefs.putFloat("rWarn", rWarn);
    prefs.putFloat("rCrit", rCrit); prefs.putFloat("rOff", rOff);
  }
  else if (c == "sim_fault") { simMode = 1; simUntil = millis() + (uint32_t)(d["duration"] | 20) * 1000; }
  else if (c == "sim_stop")  { simMode = 2; simUntil = millis() + (uint32_t)(d["duration"] | 20) * 1000; }
  else if (c == "sim_end")   simMode = 0;
}

void acknowledge() {
  JsonDocument d; d["id"] = KEY; d["by"] = "operateur"; d["phase"] = PH_CODE[phase];
  cp::publishJson("maint/" + KEY + "/ack", d);
  if (simMode == 1) simMode = 0;
  M5.Speaker.tone(1600, 80);
}

// ---------------------------------------------------------------- UI -------
ui::Button bAck   = {20, 612, 295, 88, "Acquitter", ui::BLUE};
ui::Button bLearn = {335, 612, 295, 88, "Apprendre normal", ui::MUTED};
ui::Button bFault = {650, 612, 295, 88, "Simuler panne", ui::RED};
ui::Button bStop  = {965, 612, 295, 88, "Simuler arret", ui::GREY};
String sigS, sigG, sigR;

String dur(uint32_t s) {
  char b[32];
  if (s < 3600) snprintf(b, sizeof b, "%u min %02u s", (unsigned)(s / 60), (unsigned)(s % 60));
  else snprintf(b, sizeof b, "%u h %02u min", (unsigned)(s / 3600), (unsigned)((s % 3600) / 60));
  return b;
}

void drawStatic() {
  M5.Display.fillScreen(ui::BG);
  cp::drawHeader("Machine " + String(MACHINE_NUM) + " - " MACHINE_NAME, "Maintenance (vibrations)");
  ui::panel(20, 348, 600, 244, "Densite des impulsions (pulses/s)");
  ui::panel(640, 92, 620, 500, "Historique et plan de maintenance");
  bAck.draw(); bLearn.draw(); bFault.draw(); bStop.draw();
  sigS = sigG = sigR = "";
}

void drawStatus() {
  uint32_t s = (millis() - phaseSince) / 1000;
  // === ALIGNEMENT apprenti : compteur cumulatif lu pour l'affichage ===========
  uint32_t total; portENTER_CRITICAL(&mux); total = g_total; portEXIT_CRITICAL(&mux);
  String sig = String(phase) + reason + s + simMode + learnLeft + severity + total;
  if (sig == sigS) return;
  sigS = sig;
  uint16_t c = PH_COL(phase);
  M5.Display.fillRoundRect(20, 92, 600, 180, 10, c);
  ui::text(PH_FR[phase], 320, 146, &fonts::FreeSansBold24pt7b, ui::WHITE, c, middle_center, 1.3f);
  ui::text("depuis " + dur(s), 320, 204, &fonts::FreeSansBold12pt7b, ui::WHITE, c, middle_center);
  String info = reason;
  if (simMode) info = "SIMULATION " + String(simMode == 1 ? "panne (dense)" : "arret");
  if (learnLeft) info = "Apprentissage... " + String(learnLeft / TICKS_PER_S) + " s";
  if (info.length()) ui::text(info, 320, 234, &fonts::FreeSans12pt7b, ui::WHITE, c, middle_center);
  // === ALIGNEMENT apprenti : total de declenchements affiche sur l'ecran ======
  ui::text("Declenchements : " + String(total), 320, 258, &fonts::FreeSans12pt7b, ui::WHITE, c, middle_center);

  // severity bar under the status box
  int bx = 20, by = 288, bw = 600, bh = 46;
  M5.Display.fillRoundRect(bx, by, bw, bh, 8, ui::PANEL);
  M5.Display.drawRoundRect(bx, by, bw, bh, 8, ui::LINE);
  int fw = (bw - 8) * severity / 100;
  uint16_t sc = severity < 60 ? ui::GREEN : severity < 85 ? ui::AMBER : ui::RED;
  if (fw > 0) M5.Display.fillRoundRect(bx + 4, by + 4, fw, bh - 8, 6, sc);
  char sv[40]; snprintf(sv, sizeof sv, "Severite %d%%   -   %.1f pulses/s", severity, rateEMA);
  ui::text(sv, bx + bw / 2, by + bh / 2, &fonts::FreeSansBold12pt7b, ui::INK, (fw > bw / 2 ? sc : ui::PANEL), middle_center);
}

void drawGauge() {
  String sig = String(histI) + rRun + rWarn + rCrit;
  if (sig == sigG) return;
  sigG = sig;
  int gx = 40, gy = 398, gw = 560, gh = 150;
  M5.Display.fillRect(gx - 12, gy - 12, gw + 24, gh + 44, ui::PANEL);
  float vmax = fmaxf(rCrit * 1.4f, 1.0f);
  for (int i = 0; i < HIST_TICKS; i++) if (rateHist[i] > vmax) vmax = rateHist[i];
  auto Y = [&](float v) { return gy + gh - (int)(v / vmax * gh); };
  // bands
  M5.Display.fillRect(gx, Y(vmax), gw, Y(rCrit) - Y(vmax), ui::c565(250, 226, 226)); // crit zone
  M5.Display.fillRect(gx, Y(rCrit), gw, Y(rWarn) - Y(rCrit), ui::c565(252, 243, 222)); // warn zone
  M5.Display.drawFastHLine(gx, Y(rCrit), gw, ui::RED);
  M5.Display.drawFastHLine(gx, Y(rWarn), gw, ui::AMBER);
  M5.Display.drawFastHLine(gx, Y(rRun),  gw, ui::GREEN);
  M5.Display.drawFastHLine(gx, Y(rOff),  gw, ui::GREY);
  M5.Display.drawRect(gx, gy, gw, gh, ui::LINE);
  int px = -1, py = 0;
  for (int i = 0; i < HIST_TICKS; i++) {
    float v = rateHist[(histI + i) % HIST_TICKS];
    int x = gx + i * gw / (HIST_TICKS - 1), y = Y(v);
    if (px >= 0) { M5.Display.drawLine(px, py, x, y, ui::BLUE); M5.Display.drawLine(px, py + 1, x, y + 1, ui::BLUE); }
    px = x; py = y;
  }
  char b[80];
  snprintf(b, sizeof b, "pulses/s %.1f   seuils run %.0f / warn %.0f / crit %.0f   irreg %.2f",
           rateEMA, rRun, rWarn, rCrit, cv);
  ui::text(b, gx, gy + gh + 10, &fonts::FreeSans9pt7b, ui::INK, ui::PANEL);
}

void drawRight() {
  String sig = String(bDay) + bWeek + mtbf + mttr + prevDate + prevTask + curDate + curTask + abnBoot;
  if (sig == sigR) return;
  sigR = sig;
  int x = 660, y = 140;
  M5.Display.fillRect(650, 136, 600, 446, ui::PANEL);
  const char* lab[2] = {"Pannes 24 h", "Pannes 7 jours"};
  int val[2] = {bDay, bWeek};
  for (int i = 0; i < 2; i++) {
    int bx = x + i * 295;
    M5.Display.fillRoundRect(bx, y, 280, 130, 10, ui::BG);
    ui::text(lab[i], bx + 16, y + 14, &fonts::FreeSans12pt7b, ui::MUTED, ui::BG);
    uint16_t c = val[i] > 0 ? ui::RED : ui::INK;
    ui::text(val[i] < 0 ? String("--") : String(val[i]), bx + 140, y + 82, &fonts::Font7, c, ui::BG, middle_center, 1.2f);
  }
  y += 150;
  char b[80];
  snprintf(b, sizeof b, "MTBF %s   MTTR %s   (episodes critiques depuis demarrage: %u)",
           mtbf < 0 ? "--" : (String(mtbf, 1) + " h").c_str(),
           mttr < 0 ? "--" : (String(mttr, 1) + " min").c_str(), (unsigned)abnBoot);
  ui::text(b, x, y, &fonts::FreeSans9pt7b, ui::MUTED, ui::PANEL);
  y += 36;
  M5.Display.fillRoundRect(x, y, 575, 110, 10, ui::c565(225, 240, 250));
  ui::text("Prochaine action preventive", x + 16, y + 12, &fonts::FreeSans12pt7b, ui::BLUE, ui::c565(225, 240, 250));
  ui::text(prevDate.length() ? prevDate : String("non planifiee"), x + 16, y + 46, &fonts::FreeSansBold12pt7b, ui::INK, ui::c565(225, 240, 250));
  ui::text(prevTask, x + 16, y + 78, &fonts::FreeSans12pt7b, ui::INK, ui::c565(225, 240, 250));
  y += 126;
  M5.Display.fillRoundRect(x, y, 575, 110, 10, ui::c565(252, 236, 220));
  ui::text("Prochaine action curative", x + 16, y + 12, &fonts::FreeSans12pt7b, ui::c565(170, 90, 10), ui::c565(252, 236, 220));
  ui::text(curDate.length() ? curDate : String("aucune"), x + 16, y + 46, &fonts::FreeSansBold12pt7b, ui::INK, ui::c565(252, 236, 220));
  ui::text(curTask, x + 16, y + 78, &fonts::FreeSans12pt7b, ui::INK, ui::c565(252, 236, 220));
}

void drawAll() { drawStatic(); drawStatus(); drawGauge(); drawRight(); }

// ---------------------------------------------------------------- setup ----
void setup() {
  cp::initDisplay();
  // === ALIGNEMENT apprenti : console serie a 115200 bauds =====================
  // L'apprenti s'appuyait beaucoup sur le moniteur serie ; on la garde.
  // (Son connectWifi()/connectMQTT() ne sont plus necessaires : la couche
  //  commune cp:: gere deja la connexion WiFi Tab5, MQTT, le testament LWT et
  //  la reconnexion automatique.)
  Serial.begin(115200);
  Serial.println("CPLab_Maint - demarrage (capteur vibration DFRobot V2)");
  prefs.begin("cplab", false);
  rRun  = prefs.getFloat("rRun",  RATE_RUN_DEFAULT);
  rOff  = prefs.getFloat("rOff",  RATE_OFF_DEFAULT);
  rWarn = prefs.getFloat("rWarn", RATE_WARN_DEFAULT);
  rCrit = prefs.getFloat("rCrit", RATE_CRIT_DEFAULT);

  pinMode(VIB_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(VIB_PIN), vibISR, VIB_ACTIVE_LOW ? FALLING : RISING);
  phaseSince = millis();

  cp::onMessage = onMsg; cp::onSubscribe = onSub; cp::onAction = onAct;
  cp::begin(DEV, "maint", "maint", "Machine " + String(MACHINE_NUM) + " " MACHINE_NAME);
  drawAll();
}

void loop() {
  M5.update();
  cp::loop();

  if (millis() - lastTick >= TICK_MS) { lastTick = millis(); tick(); }
  if (millis() - lastPub > 5000) publishState();     // refresh at least every 5 s
  // === ALIGNEMENT apprenti : publication compat 1x/seconde (COMPAT_PERIOD_MS) ==
  if (millis() - compatLast >= COMPAT_PERIOD_MS) publishCompat();

  auto t = M5.Touch.getDetail();
  if (t.wasPressed()) {
    if (cp::overlayTouch()) {}
    else if (bAck.contains(t.x, t.y)) acknowledge();
    else if (bLearn.contains(t.x, t.y)) { learnLeft = 10 * TICKS_PER_S; learnSum = 0; learnN = 0; }
    else if (bFault.contains(t.x, t.y)) { simMode = 1; simUntil = millis() + 20000; }
    else if (bStop.contains(t.x, t.y))  { simMode = 2; simUntil = millis() + 20000; }
  }

  cp::service();
  if (cp::requestRedraw) { cp::requestRedraw = false; drawAll(); }
  static uint32_t lastUi = 0;
  if (cp::canDraw() && millis() - lastUi > 250) { lastUi = millis(); drawStatus(); drawGauge(); drawRight(); }
}
