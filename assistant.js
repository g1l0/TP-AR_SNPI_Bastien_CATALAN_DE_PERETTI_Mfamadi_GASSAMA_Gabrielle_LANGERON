/* assistant.js - Assistant de supervision CP Lab 400 (regles locales, hors ligne, lecture seule)
   A charger APRES le script principal : <script src="assistant.js"></script> juste avant </body> */
(function () {
"use strict";

// ---------- interface ----------
const css = `
#ai-btn{position:fixed;right:20px;bottom:20px;width:56px;height:56px;border-radius:50%;border:0;background:var(--blue);color:#fff;cursor:pointer;box-shadow:0 4px 14px rgba(0,0,0,.3);z-index:50;display:grid;place-items:center}
#ai-btn i{position:absolute;top:2px;right:2px;width:14px;height:14px;border-radius:50%;background:var(--alarm);border:2px solid #fff;display:none}
#ai-btn.alert i{display:block}
#ai{position:fixed;right:20px;bottom:90px;width:360px;max-width:calc(100vw - 40px);height:500px;max-height:calc(100vh - 120px);background:var(--panel);border:1px solid var(--line);border-radius:8px;box-shadow:0 8px 28px rgba(0,0,0,.3);display:none;flex-direction:column;z-index:50;overflow:hidden}
#ai.open{display:flex}
#ai header{background:var(--ink);color:#fff;padding:10px 14px;display:flex;align-items:center;gap:8px}
#ai header b{font:600 18px var(--f-num)} #ai header span{font-size:12px;color:#9fb3c3}
#ai header span{margin-right:auto}
#ai header button{background:none;border:1px solid transparent;border-radius:6px;color:#fff;font-size:22px;line-height:1;cursor:pointer;width:38px;height:38px;display:grid;place-items:center}
#ai header .vt::before{content:"";width:22px;height:22px;background:currentColor;-webkit-mask:var(--m) center/contain no-repeat;mask:var(--m) center/contain no-repeat}
#ai header .vt[aria-pressed=true]{background:var(--run);border-color:#fff}
#ai-log{flex:1;overflow:auto;padding:12px;display:flex;flex-direction:column;gap:8px;background:var(--alu)}
#ai-log .m{max-width:88%;padding:8px 11px;border-radius:8px;font-size:14px;line-height:1.4}
#ai-log .b{background:var(--panel);border:1px solid var(--line);align-self:flex-start}
#ai-log .u{background:var(--blue);color:#fff;align-self:flex-end}
#ai-chips{display:flex;flex-wrap:wrap;gap:6px;padding:8px 12px 0}
#ai-chips button{border:1px solid var(--blue);background:none;color:var(--blue);border-radius:999px;padding:3px 10px;font-size:13px;cursor:pointer}
#ai-in{display:flex;gap:6px;padding:10px 12px}
#ai-in input{flex:1;border:1px solid var(--line);border-radius:4px;padding:7px 9px;background:var(--panel);color:var(--ink)}
#ai-in button{background:var(--blue);color:#fff;border:0;border-radius:4px;padding:7px 12px;cursor:pointer}
#toast{bottom:90px}`;
const st = document.createElement("style"); st.textContent = css; document.head.append(st);

const host = document.createElement("div");
host.innerHTML = `
<button id="ai-btn" aria-label="Ouvrir l'assistant" aria-expanded="false"><svg viewBox="0 0 24 24" width="26" height="26" fill="currentColor" aria-hidden="true"><path d="M4 3h16a2 2 0 0 1 2 2v11a2 2 0 0 1-2 2H9l-5 4v-4a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2z"/></svg><i></i></button>
<section id="ai" role="dialog" aria-label="Assistant de supervision">
  <header><b>Assistant</b><span>lecture seule</span><button id="ai-spk" class="vt" aria-pressed="false" aria-label="Lecture a voix haute des reponses" title="Lecture a voix haute"></button><button id="ai-mic" class="vt" aria-pressed="false" aria-label="Ecoute vocale mains libres" title="Ecoute vocale (mains libres)"></button><button id="ai-x" aria-label="Fermer l'assistant">&times;</button></header>
  <div id="ai-log" aria-live="polite"></div>
  <div id="ai-chips"></div>
  <div id="ai-in"><input id="ai-q" placeholder="Posez votre question..." aria-label="Votre question" autocomplete="off"><button id="ai-go">Envoyer</button></div>
</section>`;
document.body.append(...host.children);
const btn = document.getElementById("ai-btn"), panel = document.getElementById("ai"),
      log = document.getElementById("ai-log"), input = document.getElementById("ai-q");

// ---------- outils ----------
const ST = ["st1", "st2", "st3", "st4"], MS = ["m1", "m2", "m3", "m4"];
const STATE = { RUN: "en marche", WAIT: "en attente", OFF: "a l'arret", ABNORMAL: "en anomalie" };
const norm = s => String(s).toLowerCase().normalize("NFD").replace(/[\u0300-\u036f]/g, "").replace(/[^a-z0-9]+/g, " ").trim();
const hit = (q, k) => k.length <= 3 ? (" " + q + " ").includes(" " + k + " ") : q.includes(k);
const li = a => a.map(x => "&bull; " + x).join("<br>");
const where = (tab, bloc) => `Onglet <b>${tab}</b>, bloc &laquo; ${bloc} &raquo;`;
const connected = () => typeof client !== "undefined" && !!client && client.connected;
const hasData = () => Object.keys(S.stations).length + Object.keys(S.machines).length > 0;
const NODATA = "Je ne recois aucune donnee pour l'instant. Verifiez l'adresse du broker (en haut a droite) et que Node-RED et les Tab5 publient bien sur <b>cplab/#</b>.";

// ---------- donnees en direct ----------
function stTxt(k) {
  const s = S.stations[k], i = k.slice(2);
  if (!s) return `<b>Poste ${i}</b> : pas de donnees.`;
  const t = Number(S.order.takt_s) || 0; let c = "";
  if (s.cycle_ms) { const r = s.cycle_ms / 1000; c = `, cycle ${r.toFixed(1)} s` + (t ? (r <= t ? ` (dans le takt de ${t} s)` : ` (au-dessus du takt de ${t} s)`) : ""); }
  return `<b>Poste ${i}</b>${s.name ? " " + esc(s.name) : ""} : ${STATE[s.state] || esc(s.state || "?")}, <b>${s.count ?? "--"}</b> pieces, ${s.cadence ?? 0} pcs/min${c}.`;
}
function bufTxt() {
  const max = wipMax(), out = [];
  for (let i = 0; i < 3; i++) {
    const a = S.stations[ST[i]], b = S.stations[ST[i + 1]];
    if (!a || !b) { out.push(`Poste ${i + 1} vers ${i + 2} : en attente de donnees.`); continue; }
    const w = a.count - b.count;
    const v = w < 0 ? "ecart de comptage, a verifier" : w > max ? "limite depassee : le poste amont doit s'arreter (stop kanban)" : w === max ? "plein, limite atteinte" : "de la place, le poste amont peut produire";
    out.push(`Poste ${i + 1} vers ${i + 2} : WIP <b>${w}</b> / ${max}, ${v}.`);
  }
  return li(out);
}
function bottleneck() {
  let b = null; ST.forEach(k => { const s = S.stations[k]; if (s && s.cycle_ms && (!b || s.cycle_ms > b.c)) b = { k, c: s.cycle_ms }; });
  return b ? `Le goulot est le <b>poste ${b.k.slice(2)}</b> avec un cycle de ${(b.c / 1000).toFixed(1)} s.` : "Pas encore assez de mesures de cycle pour identifier le goulot.";
}
function colorsTxt() {
  const q = S.order.qty || {}, out = [];
  COLORS.forEach(c => { const n = Number(S.color[c]) || 0, t = Number(q[c]) || 0; out.push(`${COL_FR[c]} : <b>${n}</b>${t ? " / " + t + (n >= t ? " (termine)" : "") : ""}`); });
  const u = Number(S.color.UNKNOWN) || 0; if (u) out.push(`Inconnu : <b>${u}</b> (couleur non reconnue)`);
  return (S.order.of ? `OF <b>${esc(S.order.of)}</b> :<br>` : "Aucun OF recu pour l'instant.<br>") + li(out);
}
function mTxt(id) {
  const m = S.machines[id], s = S.stats[id] || {};
  if (!m) return `<b>${id.toUpperCase()}</b> : pas de donnees.`;
  let t = `<b>${id.toUpperCase()}</b>${m.name ? " " + esc(m.name) : ""} : ${STATE[m.state] || esc(m.state)}${m.since_s != null ? " depuis " + since(m.since_s) : ""}${m.reason ? " (" + esc(m.reason) + ")" : ""}${m.sim ? " [simulation]" : ""}.`;
  t += `<br>Pannes : ${s.day ?? "--"} sur 24 h, ${s.week ?? "--"} sur 7 jours, MTTR ${s.mttr_min ?? "--"} min.`;
  t += `<br>Preventive : ${s.next_prev ? esc(s.next_prev.date + " " + s.next_prev.task) : "non planifiee"} &middot; Curative : ${s.next_cur ? esc(s.next_cur.date + " " + s.next_cur.task) : "aucune"}.`;
  return t;
}
const machinesTxt = () => MS.map(mTxt).join("<br><br>");
function pannesTxt() {
  const bad = MS.filter(id => S.machines[id] && S.machines[id].state === "ABNORMAL");
  return (bad.length ? `<b>${bad.length} machine(s) en anomalie :</b><br>` + bad.map(mTxt).join("<br><br>") : "Aucune machine en anomalie actuellement.") +
    "<br><br>" + li(MS.filter(id => S.stats[id]).map(id => `${id.toUpperCase()} : ${S.stats[id].day ?? "--"} panne(s)/24 h, ${S.stats[id].week ?? "--"}/7 j, MTTR ${S.stats[id].mttr_min ?? "--"} min`));
}
function planTxt() {
  return li(MS.map(id => { const s = S.stats[id] || {}; return `${id.toUpperCase()} : preventive ${s.next_prev ? esc(s.next_prev.date + " " + s.next_prev.task) : "non planifiee"}, curative ${s.next_cur ? esc(s.next_cur.date + " " + s.next_cur.task) : "aucune"}`; }));
}
function tab5Txt() {
  const l = Object.values(S.devices);
  if (!l.length) return "Aucune Tab5 vue pour l'instant.";
  const off = l.filter(d => !d.online).map(d => esc(d.id));
  return `<b>${l.length - off.length}</b> Tab5 en ligne sur ${l.length}.` + (off.length ? `<br>Hors ligne : ${off.join(", ")}.` : "<br>Toutes sont en ligne.");
}
function andonTxt() {
  if (!S.andon.length) return "Aucun appel Andon depuis l'ouverture de la page.";
  const a = S.andon[0];
  return `${S.andon.length} appel(s) Andon. Dernier : <b>${a.type === "quality" ? "alerte qualite" : "appel superviseur"}</b> depuis ${esc(a.from)} a ${hm(a.ts)}.`;
}
function connTxt() {
  return (connected() ? "Le broker est <b>connecte</b>." : "Le broker est <b>deconnecte</b> : verifiez l'adresse en haut a droite puis cliquez sur Connecter.") +
    ` Donnees recues : ${Object.keys(S.stations).length} poste(s), ${Object.keys(S.machines).length} machine(s), ${Object.keys(S.devices).length} Tab5.`;
}
function resume() {
  if (!hasData()) return connTxt() + "<br>" + NODATA;
  const s4 = S.stations.st4, tot = COLORS.reduce((t, c) => t + (Number(S.order.qty?.[c]) || 0), 0);
  const bad = MS.filter(id => S.machines[id] && S.machines[id].state === "ABNORMAL");
  const off = Object.values(S.devices).filter(d => !d.online).length;
  return li([
    connected() ? "Broker connecte." : "Broker <b>deconnecte</b>.",
    `Sorties de ligne : <b>${s4?.count ?? "--"}${tot ? " / " + tot : ""}</b>${S.order.of ? " (OF " + esc(S.order.of) + ")" : ""}.`,
    bottleneck(),
    bad.length ? `<b>Anomalie sur ${bad.map(x => x.toUpperCase()).join(", ")}.</b>` : "Aucune machine en anomalie.",
    S.andon.length ? andonTxt() : "Pas d'appel Andon.",
    off ? `${off} Tab5 hors ligne.` : "Toutes les Tab5 vues sont en ligne."
  ]);
}
const postesTxt = () => ST.map(stTxt).join("<br>");

// ---------- sujets : k = mots-cles, d = donnees, g = guide, x = explication ----------
const need = f => () => hasData() || f === connTxt ? f() : NODATA;
const TOPICS = [
  { k: ["resume", "situation", "etat general", "global", "bilan", "vue d ensemble", "statut", "ca va"], d: resume },
  { k: ["of", "ordre", "fabrication", "lancer", "quantite", "objectif", "couleur", "rouge", "vert", "bleu", "noir"], d: colorsTxt,
    g: `Pour lancer un ordre de fabrication : ${where("Production", "Ordre de fabrication")}. Renseignez le numero d'OF, les quantites par couleur, le takt (s) et le WIP max, puis cliquez sur <b>Lancer l'OF</b>.` },
  { k: ["zero", "remettre", "reset", "raz"],
    g: `Bouton <b>Remettre les compteurs a zero</b> (${where("Production", "Ordre de fabrication")}). Une confirmation est demandee, puis les compteurs des 4 postes repassent a 0.` },
  { k: ["poste", "production", "ligne", "cadence", "pieces", "avancement", "sorties", "compteur"], d: postesTxt,
    g: "Onglet <b>Production</b>, en haut : la ligne est schematisee avec une carte par poste (compteur, cadence, cycle compare au takt) et les buffers entre les postes." },
  { k: ["wip", "buffer", "kanban", "en cours", "stock"], d: bufTxt,
    x: "Le <b>WIP</b> (en-cours) est le nombre de pieces entre deux postes : compteur du poste amont moins compteur du poste aval. Il est limite par le &laquo; WIP max &raquo; de l'OF (principe kanban) : au-dela, le poste amont doit s'arreter.",
    g: "Les buffers sont les rectangles entre les cartes de poste (onglet <b>Production</b>) : chaque case pleine est une piece en attente." },
  { k: ["takt", "temps de cycle", "cycle"], d: postesTxt,
    x: "Le <b>takt</b> est le temps cible par piece (en secondes), fixe dans l'OF. Sur la carte d'un poste, le cycle est vert s'il respecte le takt, orange jusqu'a +15 %, rouge au-dela." },
  { k: ["goulot", "bottleneck", "plus lent", "ralentit", "limite la ligne"], d: () => bottleneck(),
    x: "Le <b>goulot</b> est le poste dont le cycle est le plus long : c'est lui qui limite la cadence de toute la ligne." },
  { k: ["machine", "m1", "m2", "m3", "m4", "vibration", "activite", "etat machine"], d: machinesTxt,
    g: "Onglet <b>Maintenance</b> : une carte par machine (M1 a M4) avec l'etat, les pannes, le MTTR, les prochaines actions et la jauge de vibration." },
  { k: ["panne", "anomalie", "defaut", "alarme", "mttr", "arret"], d: pannesTxt,
    x: "Le <b>MTTR</b> est le temps moyen de reparation en minutes. Il est fourni avec les statistiques de pannes de chaque machine (carte dans l'onglet Maintenance)." },
  { k: ["plan", "planifier", "preventive", "curative", "prochaine"], d: planTxt,
    g: `${where("Maintenance", "Planifier les actions")} : choisissez la machine, saisissez la date et la tache preventive et/ou curative, puis <b>Enregistrer le plan</b>.` },
  { k: ["acquitter", "acquittement", "ack", "valider"],
    g: "Sur la carte de la machine (onglet <b>Maintenance</b>), bouton <b>Acquitter</b> : il informe le systeme que l'anomalie est prise en compte." },
  { k: ["apprendre", "learn", "seuil", "seuils"],
    g: "Bouton <b>Apprendre</b> sur la carte machine : il envoie la commande &laquo; learn &raquo; a la Tab5 de la machine (apprentissage des seuils d'activite affiches sous la jauge, selon le firmware de la Tab5)." },
  { k: ["simuler", "simulation", "sim"],
    g: "Sur la carte machine : <b>Simuler panne</b> declenche une panne fictive pour tester la chaine, et <b>Fin simulation</b> la termine. L'etat affiche alors &laquo; (simulation) &raquo;." },
  { k: ["tab5", "tablette", "appareil", "hors ligne", "en ligne", "wifi", "rssi", "firmware"], d: tab5Txt,
    g: `${where("Tab5 et messages", "Tab5 connectees")} : etat, adresse IP, RSSI, temps de service, firmware, et boutons Message, Identifier, Redemarrer.` },
  { k: ["message", "envoyer", "ecrire", "accuse", "lecture"],
    g: `${where("Tab5 et messages", "Envoyer un message")} : choisissez le destinataire (toutes, groupe production, groupe maintenance ou une Tab5), le niveau (information, attention, alarme), la duree et le texte (sans accents de preference), puis <b>Envoyer le message</b>. Les accuses de lecture s'affichent a droite.` },
  { k: ["identifier", "redemarrer", "reboot", "redemarrage"],
    g: "Dans &laquo; Tab5 connectees &raquo; : <b>Identifier</b> permet de reperer une tablette, <b>Redemarrer</b> la relance (confirmation demandee)." },
  { k: ["andon", "qualite", "superviseur", "appel"], d: andonTxt,
    x: "L'<b>Andon</b> est un appel depuis un poste : alerte qualite ou appel superviseur. Les appels s'affichent dans le bloc Andon de l'onglet Production." },
  { k: ["connexion", "connecte", "deconnecte", "broker", "mqtt", "donnees", "rien"], d: connTxt },
  { k: ["onglet", "navigation", "menu", "page", "interface", "trouver"],
    g: li(["<b>Production</b> : la ligne, l'OF, les couleurs, l'Andon.", "<b>Maintenance</b> : les machines M1 a M4, le plan et le journal des changements d'etat.", "<b>Tab5 et messages</b> : les tablettes, l'envoi de messages et les accuses de lecture."]) }
];
const AIDE = "Je peux vous renseigner sur l'etat en direct et vous guider dans la page :" +
  li(["&laquo; resume &raquo; : situation generale", "&laquo; poste 2 &raquo;, &laquo; buffers &raquo;, &laquo; goulot &raquo;, &laquo; couleurs &raquo;", "&laquo; machine M3 &raquo;, &laquo; pannes &raquo;, &laquo; plan de maintenance &raquo;", "&laquo; Tab5 hors ligne &raquo;, &laquo; Andon &raquo;", "&laquo; comment lancer un OF ? &raquo;, &laquo; c'est quoi le WIP ? &raquo;"]) +
  "Je ne peux rien commander : je consulte et j'explique seulement.";

function answer(raw) {
  const q = norm(raw);
  if (/^(bonjour|salut|hello|coucou|bonsoir)/.test(q)) return "Bonjour ! Posez-moi une question ou tapez &laquo; aide &raquo;.";
  if (/^(merci|super|parfait)/.test(q)) return "Avec plaisir !";
  if (["aide", "help", "que peux", "sais tu", "fonctionnalites"].some(k => hit(q, k))) return AIDE;
  const howto = ["comment", "ou", "faire", "utiliser", "aller", "trouver", "ouvrir", "puis"].some(k => hit(q, k));
  const define = ["quoi", "signifie", "definition", "veut dire", "expliquer", "explique"].some(k => hit(q, k));
  const mm = q.match(/\bm([1-4])\b/), pm = q.match(/poste ([1-4])|\bst([1-4])\b/);
  if (!howto && !define) {
    if (mm) return hasData() ? mTxt("m" + mm[1]) : NODATA;
    if (pm) return hasData() ? stTxt("st" + (pm[1] || pm[2])) : NODATA;
  }
  let best = null, bs = 0;
  TOPICS.forEach(t => { const s = t.k.filter(k => hit(q, k)).length; if (s > bs) { bs = s; best = t; } });
  if (!best) return "Je n'ai pas compris. Essayez par exemple &laquo; resume &raquo;, &laquo; machine M2 &raquo; ou &laquo; comment lancer un OF ? &raquo;. Tapez &laquo; aide &raquo; pour la liste.";
  if (define && best.x) return best.x;
  if (howto && best.g) return best.g;
  if (best.d) return best.d === connTxt || best.d === bottleneck ? best.d() : (hasData() ? best.d() : NODATA);
  return best.g || best.x;
}

// ---------- comportement ----------
function add(who, html, text) {
  const d = document.createElement("div"); d.className = "m " + who;
  text ? d.textContent = html : d.innerHTML = html;
  log.append(d); log.scrollTop = log.scrollHeight;
}
function ask(t) { t = t.trim(); if (!t) return; add("u", t, true); const a = answer(t); add("b", a); say(a); }
let welcomed = false, seenTs = 0;
function toggle(open) {
  panel.classList.toggle("open", open); btn.setAttribute("aria-expanded", open);
  if (open) {
    seenTs = S.andon[0]?.ts || 0; btn.classList.remove("alert");
    if (!welcomed) { welcomed = true; add("b", "Bonjour, je suis l'assistant de supervision. Je lis les donnees de la ligne et des machines pour vous renseigner et vous guider dans la page."); }
    input.focus();
  }
}
btn.addEventListener("click", () => toggle(!panel.classList.contains("open")));
document.getElementById("ai-x").addEventListener("click", () => { toggle(false); btn.focus(); });
document.getElementById("ai-go").addEventListener("click", () => { ask(input.value); input.value = ""; input.focus(); });
input.addEventListener("keydown", e => { if (e.key === "Enter") { ask(input.value); input.value = ""; } });
panel.addEventListener("keydown", e => { if (e.key === "Escape") { toggle(false); btn.focus(); } });
const chips = document.getElementById("ai-chips");
["Resume", "Production", "Machines", "Aide"].forEach(c => {
  const b = document.createElement("button"); b.textContent = c; b.addEventListener("click", () => ask(c)); chips.append(b);
});

// ---------- mode vocal : lecture des reponses et ecoute des questions, activables separement ----------
const SVG = d => `url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'%3E%3Cpath d='${d}'/%3E%3C/svg%3E")`;
const spk = document.getElementById("ai-spk"), mic = document.getElementById("ai-mic");
spk.style.setProperty("--m", SVG("M3 9v6h4l5 5V4L7 9H3zm13.5 3A4.5 4.5 0 0 0 14 8v8a4.5 4.5 0 0 0 2.5-4zM14 3.2v2.1a7 7 0 0 1 0 13.4v2.1a9 9 0 0 0 0-17.6z"));
mic.style.setProperty("--m", SVG("M12 14a3 3 0 0 0 3-3V5a3 3 0 0 0-6 0v6a3 3 0 0 0 3 3zm5-3a5 5 0 0 1-10 0H5a7 7 0 0 0 6 6.92V21h2v-3.08A7 7 0 0 0 19 11h-2z"));
const Rec = window.SpeechRecognition || window.webkitSpeechRecognition, TTS = "speechSynthesis" in window;
let speakOn = false, listenOn = false, speaking = false, rec = null;
const plain = h => { const d = document.createElement("div"); d.innerHTML = h.replace(/<br>/g, ". "); return d.textContent.replace(/[\u00ab\u00bb\u2022]/g, "").replace(/pcs\/min/g, "pieces par minute").replace(/ \/ /g, " sur ").replace(/\s+/g, " ").trim(); };
function startRec() { if (listenOn && rec && !speaking) try { rec.start(); } catch (e) {} }
function stopRec() { if (rec) try { rec.stop(); } catch (e) {} }
function say(h) {
  if (!speakOn || !TTS) return;
  speechSynthesis.cancel();
  const u = new SpeechSynthesisUtterance(plain(h)); u.lang = "fr-FR";
  const done = () => { speaking = false; startRec(); };
  u.onstart = () => { speaking = true; stopRec(); }; u.onend = done; u.onerror = done;
  speechSynthesis.speak(u);
}
function setSpeak(on) {
  if (on && !TTS) { add("b", "Ce navigateur ne sait pas lire a voix haute."); return; }
  speakOn = on; spk.setAttribute("aria-pressed", on);
  if (on) say("Lecture vocale activee."); else if (TTS) speechSynthesis.cancel();
}
function setListen(on, msg) {
  if (on && !Rec) { add("b", "Ce navigateur ne gere pas l'ecoute vocale. Utilisez Chrome ou Edge."); return; }
  listenOn = on; mic.setAttribute("aria-pressed", on);
  if (on) startRec(); else stopRec();
  if (msg) add("b", msg);
}
if (Rec) {
  rec = new Rec(); rec.lang = "fr-FR"; rec.continuous = true; rec.interimResults = false;
  rec.onresult = e => { if (speaking) return; if (!panel.classList.contains("open")) toggle(true); ask(e.results[e.results.length - 1][0].transcript); };
  rec.onend = startRec;
  rec.onerror = e => {
    if (e.error === "not-allowed" || e.error === "service-not-allowed") setListen(false, "Micro refuse : autorisez le micro dans le navigateur, et ouvrez la page avec Live Server (adresse localhost).");
    else if (e.error === "network") setListen(false, "La reconnaissance vocale demande internet (Chrome ou Edge). Ecoute desactivee.");
  };
}
spk.addEventListener("click", () => setSpeak(!speakOn));
mic.addEventListener("click", () => { setListen(!listenOn); if (listenOn) add("b", "Ecoute activee : parlez, par exemple &laquo; resume &raquo; ou &laquo; machine M2 &raquo;."); });

// surveillance : pastille rouge si le panneau est ferme + annonce vocale des defauts et du retour a la normale
let prevBad = "";
setInterval(() => {
  const bad = MS.filter(id => S.machines[id] && S.machines[id].state === "ABNORMAL"), key = bad.join(",");
  if (key !== prevBad) {
    if (bad.length) say(`Attention : anomalie sur ${bad.map(x => x.toUpperCase()).join(" et ")}.`);
    else if (prevBad) say("Tout est regle : plus aucune anomalie.");
    prevBad = key;
  }
  if (panel.classList.contains("open")) return;
  btn.classList.toggle("alert", !!(bad.length || (S.andon.length && S.andon[0].ts > seenTs)));
}, 2000);
})();