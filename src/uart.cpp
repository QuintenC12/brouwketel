/*
 * uart.cpp - koppeling met Niels ESP via een seriële kabel (UART)
 *
 * Sensor, SSR, pomp, zoemer en de verbinding met de MQTT-server hangen
 * allemaal aan Niels ESP. Beide kanten sturen elkaar tekstregels:
 *     onderwerp {json}
 * De onderwerpen staan in include/niels_uart.h, het regelboekje in het project.
 *
 * hw_tick() (elke loop) leest binnenkomende regels, stuurt om de 200 ms
 * brouw/stuur en elke seconde brouw/status, en stuurt meldingen opnieuw
 * als er geen ack komt. De andere functies geven de laatst ontvangen
 * waarden terug, of sturen meteen een bericht.
 *
 * Hier staat alleen de kabel en het protocol. Of een recept klopt, beslist
 * brouwproces.cpp; de instellingen in flash staan in instellingen.cpp.
 */
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_random.h>
#include <string.h>
#include "ui/screens.h"
#include "ui/actions.h"
#include "hardware.h"
#include "board.h"
#include "brouwer.h"
#include "niels_uart.h"

// Niels ESP hangt aan twee poorten van het CrowPanel:
//   UART0-poort   IO43 = TX (naar Niels ESP) en GND
//   GPIO_D-poort  IO38 = RX (van Niels ESP)
// Niet de gewone RX (IO44): daar kwamen berichten van Niels ESP niet of maar af en
// toe aan. Vermoedelijk stoort de USB-chip van het scherm, die op dezelfde lijn zit.
// Het blijft dezelfde UART als Serial. De debugberichten gaan dus ook naar
// Niels ESP, maar die negeert regels die hij niet kent. In de seriële monitor
// zie je alleen wat het scherm stuurt, niet wat Niels ESP terugstuurt.
#define PIN_NIELS_RX 38
#define PIN_NIELS_TX 43

#define STUUR_MS        200    // zo vaak brouw/stuur (ook de hartslag)
#define STATUS_MS        1000   // zo vaak brouw/status voor de webapp
#define MELD_HERHAAL_MS  500    // zo lang wachten op een ack
#define MELD_POGINGEN    6      // pogingen MET contact; zonder contact wacht een melding gewoon
#define VERSLAG_HERHAAL_MS 2000 // brouwverslag: zo lang wachten op een ack ...
#define VERSLAG_POGINGEN   30   // ... en zo vaak proberen terwijl er contact is (zonder contact: blijven wachten)
#define VERBIND_MAX_MS   30000  // zo lang mag stap 1 (verbinden) duren; op het recept wacht het scherm onbeperkt

static HardwareSerial &niels = Serial;
static bool kabel_ok = false;     // poort gestart

// Wat het scherm wil (gaat mee in elke brouw/stuur, samen met Kp/Ki/Kd uit brouw)
static float   gewenst_doel = 0;    // doeltemperatuur, 0 = verwarming uit
static bool    gewenst_pomp = false;
static Zoemer  gewenst_zoemer = ZOEMER_UIT;

// Wat Niels ESP het laatst meldde
static float    temp = -127;
static int      vermogen = 0;       // uitkomst van de PID op Niels ESP, in %
static bool     sensor_ok = false;
static bool     overtemp = false;   // Niels ESP meldt "reden":"overtemperatuur" (verwarming vergrendeld)
static bool     ooit_temp = false;
static uint32_t laatste_temp = 0;
static bool     herstart_bezig = false;    // ketel/herstart gestuurd: ok:true telt pas na HERSTART_NEGEER_MS
static uint32_t herstart_tijd = 0;
#define HERSTART_NEGEER_MS 300             // een ketel/temp van vlak voor de herstart telt niet

// Het foutscherm komt niet bij één storing van een seconde, pas als het blijft duren.
// Niels ESP wacht hier niet op: die zet de verwarming bij een slechte meting zelf meteen uit.
#define SLECHTE_METINGEN_MAX 3             // zoveel slechte metingen na elkaar = sensorfout
#define FOUT_STIL_MS         4000          // zo lang geen ketel/temp = geen contact
static int      slechte_metingen = 0;
static uint32_t zoemer_tot = 0;            // hw_zoemer_kort: zoemer uit op dit moment (0 = niet)

// Configuratiemodus (schakelaar op Instellingen) en wat Niels ESP over het netwerk meldt
static bool     gewenst_config = false;     // stand van de schakelaar Modus (net/modus alleen bij een verandering)
static bool     hotspot_gezien = false;     // sinds de schakelaar op configuratie ging: Niels ESP meldde modus "configuratie"
static bool     wifi_weg_gezien = false;    // sinds de schakelaar op configuratie ging: Niels ESP meldde wifi uit
static bool     niels_wifi = false, niels_mqtt = false, niels_server = false, niels_config = false;
static bool     ooit_toestand = false;
#define VRAAG_MS         2000               // zo vaak net/vraag zolang er nog geen net/toestand kwam
static uint32_t vorige_vraag = 0;

// Verbinden met de server: 0 = niet bezig, 1 = wacht op "verbonden",
// 2 = wacht op het recept, 3 = klaar, even het laatste vinkje tonen
static int      verbind_fase = 0;
static uint32_t verbind_tijd = 0;

// Meldingen die nog op een ack wachten
struct Melding {
    uint16_t nr;
    char     regel[320];   // schema_gewijzigd met 4 stappen is ~230 tekens
    uint32_t verstuurd;
    uint8_t  pogingen;
};
#define MAX_WACHTEND 16
static Melding  wachtend[MAX_WACHTEND];
static int      aantal_wachtend = 0;
static uint16_t volgnummer = 0;  // bij het opstarten willekeurig gezet, zie hw_init

/* Niels onthoudt de laatste nummers om dubbele berichten te negeren. Na een
 * herstart van het scherm opnieuw bij 1 beginnen zou dus dezelfde nummers geven
 * als de vorige keer, en dan gooit Niels bv. "stop" of het verslag weg (wel een
 * ack, geen MQTT). Daarom een willekeurig beginpunt, en nooit 0. */
static uint16_t volgend_nr() {
    if (++volgnummer == 0) volgnummer = 1;
    return volgnummer;
}

// Brouwverslag dat op een ack wacht (eigen buffer: te lang voor een melding)
static char     verslag_regel[NIELS_MAX_REGEL + 1];
static uint16_t verslag_nr = 0;
static uint32_t verslag_tijd = 0;
static uint8_t  verslag_pogingen = 0;        // 0 = niets te versturen
static void     verslag_herhalen();
static void     verslag_uit_flash();

/* Het verslag staat ook in flash tot Niels ESP het bevestigt. Valt de stroom
 * weg of komt er nooit een ack, dan gaat het na de volgende opstart opnieuw. */
static Preferences verslag_flash;
static void verslag_bewaren(const char *json) {
    verslag_flash.begin("verslag", false);
    if (json) verslag_flash.putString("json", json);
    else      verslag_flash.remove("json");
    verslag_flash.end();
    board_scherm_herstel();   // flash schrijven kan het beeld doen verschuiven
}

/* ---------------- versturen ---------------- */

static void stuur(const char *onderwerp, JsonDocument &doc) {
    if (!kabel_ok) return;
    niels.print(onderwerp);
    niels.print(' ');
    serializeJson(doc, niels);
    niels.print('\n');
}

static void stuur_stuur() {
    JsonDocument doc;
    doc["doel"] = gewenst_doel;
    doc["kp"] = brouw.pid_kp;
    doc["ki"] = brouw.pid_ki;
    doc["kd"] = brouw.pid_kd;
    doc["pomp"] = gewenst_pomp;
    doc["zoemer"] = gewenst_zoemer == ZOEMER_ALARM ? "alarm" : gewenst_zoemer == ZOEMER_MELDING ? "melding" : "uit";
    stuur(OND_STUUR, doc);
}

static const char *fase_naam(Fase f) {
    switch (f) {
    case FASE_MAISCHEN: return "maischen";
    case FASE_SPOELEN:  return "spoelen";
    case FASE_KOKEN:    return "koken";
    default:            return "geen";
    }
}

static void stuur_status() {
    JsonDocument doc;
    doc["fase"] = fase_naam(brouw.fase);
    doc["stap"] = brouw.fase == FASE_MAISCHEN ? brouw.actieve_stap + 1 : 0;
    doc["doel"] = brouwer_doel_temp();
    doc["rest"] = brouw.resterend_s;
    doc["pauze"] = brouw.gepauzeerd;
    stuur(OND_STATUS, doc);
}

static void stuur_modus() {
    JsonDocument doc;
    doc["modus"] = gewenst_config ? "configuratie" : "werking";
    stuur(OND_NET_MODUS, doc);
}

/* net/toestand: wifi en MQTT apart, en of de hotspot open staat */
static void toestand_ontvangen(JsonDocument &doc) {
    bool wifi = doc["wifi"] | false;
    bool mqtt = doc["mqtt"] | false;
    bool online = mqtt && (doc["online"] | false);   // de server van de webapp meldt zich op de broker
    bool config = strcmp(doc["modus"] | "werking", "configuratie") == 0;
    // Configuratie klaar? Zolang de schakelaar op configuratie staat, stuurt het
    // scherm elke seconde "configuratie" en blijft (of gaat) de hotspot open.
    // Dus de schakelaar terug op werking zodra het formulier opgeslagen is:
    //  - de hotspot was open en is nu dicht, of
    //  - de wifi was weg (hotspot open) en is nu weer verbonden.
    // Niels ESP opent de hotspot zelf (bijv. de wifi uit het formulier werkt niet:
    // na 25 s zonder IP gaat de hotspot vanzelf open). Schakelaar meezetten, zodat
    // die klopt met wat er gebeurt. Niets sturen: Niels ESP staat er al.
    if (!gewenst_config && config) {
        Serial.println("[net] Niels ESP opende de hotspot zelf");
        gewenst_config = true;
        hotspot_gezien = wifi_weg_gezien = false;
        ui_zet_modus_schakelaar(true);
    }
    if (gewenst_config) {
        if (config) hotspot_gezien = true;
        if (!wifi)  wifi_weg_gezien = true;
        bool klaar = (hotspot_gezien && !config) || ((hotspot_gezien || wifi_weg_gezien) && wifi);
        if (klaar) {
            Serial.println("[net] configuratie klaar, terug naar werking");
            gewenst_config = false;
            ui_zet_modus_schakelaar(false);
            stuur_modus();
        }
    }
    // Wifi-netwerk en broker uit het hotspot-formulier van Niels ESP: alleen tonen
    const char *ssid = doc["ssid"] | "";
    const char *server = doc["server"] | "";
    uint16_t poort = doc["poort"] | 0;
    if (strcmp(ssid, brouw.wifi_ssid) != 0 || strcmp(server, brouw.server_ip) != 0 || poort != brouw.server_poort) {
        strncpy(brouw.wifi_ssid, ssid, sizeof(brouw.wifi_ssid) - 1);
        brouw.wifi_ssid[sizeof(brouw.wifi_ssid) - 1] = 0;
        strncpy(brouw.server_ip, server, sizeof(brouw.server_ip) - 1);
        brouw.server_ip[sizeof(brouw.server_ip) - 1] = 0;
        brouw.server_poort = poort;
        ui_toon_server();
    }
    if (!ooit_toestand || wifi != niels_wifi || mqtt != niels_mqtt || online != niels_server || config != niels_config) {
        niels_wifi = wifi;
        niels_mqtt = mqtt;
        niels_server = online;
        niels_config = config;
        ui_toon_netwerk(wifi, mqtt, online, config);
    }
    ooit_toestand = true;
}

/* Melding versturen en bewaren tot de ack komt */
static void stuur_melding(JsonDocument &doc) {
    if (!kabel_ok) return;
    if (aantal_wachtend == MAX_WACHTEND) {                 // vol: oudste laten vallen
        Serial.printf("[uart] melding %u kreeg geen ack\n", wachtend[0].nr);
        memmove(&wachtend[0], &wachtend[1], sizeof(Melding) * (MAX_WACHTEND - 1));
        aantal_wachtend--;
    }
    Melding &m = wachtend[aantal_wachtend++];
    m.nr = doc["nr"];
    int n = snprintf(m.regel, sizeof m.regel, "%s ", OND_MELD);
    serializeJson(doc, m.regel + n, sizeof m.regel - n);
    m.verstuurd = millis();
    m.pogingen = 1;
    niels.print(m.regel);
    niels.print('\n');
}

static bool contact();

/* Zonder contact met Niels ESP tellen de pogingen niet: de melding blijft
 * wachten en gaat opnieuw zodra Niels ESP er weer is. */
static void meldingen_herhalen() {
    if (!contact()) return;
    for (int i = 0; i < aantal_wachtend; ) {
        Melding &m = wachtend[i];
        if (millis() - m.verstuurd < MELD_HERHAAL_MS) { i++; continue; }
        if (m.pogingen >= MELD_POGINGEN) {
            Serial.printf("[uart] melding %u kreeg geen ack\n", m.nr);
            memmove(&wachtend[i], &wachtend[i + 1], sizeof(Melding) * (aantal_wachtend - i - 1));
            aantal_wachtend--;
            continue;
        }
        niels.print(m.regel);
        niels.print('\n');
        m.verstuurd = millis();
        m.pogingen++;
        i++;
    }
}

static void ack_ontvangen(uint16_t nr) {
    if (verslag_pogingen && nr == verslag_nr) {
        verslag_pogingen = 0;
        verslag_bewaren(nullptr);      // aangekomen: niet meer opnieuw sturen na een herstart
        return;
    }
    for (int i = 0; i < aantal_wachtend; i++) {
        if (wachtend[i].nr != nr) continue;
        memmove(&wachtend[i], &wachtend[i + 1], sizeof(Melding) * (aantal_wachtend - i - 1));
        aantal_wachtend--;
        return;
    }
}

/* ---------------- verbinden en recept ---------------- */

static bool contact() { return ooit_temp && millis() - laatste_temp < NIELS_STIL_MAX_MS; }

/* Voor het foutscherm: iets geduldiger dan contact(). De meldingen en het verslag
 * blijven contact() gebruiken, zodat ze tijdens een stilte geen pogingen verbruiken. */
static bool contact_voor_fout() { return ooit_temp && millis() - laatste_temp < FOUT_STIL_MS; }

static void verbinden_mislukt(int stap) {
    Serial.printf("[net] verbinden mislukt bij stap %d\n", stap);
    ui_verbind_stap(stap, VS_FOUT);
    verbind_fase = 0;
}

/* Recept uit de JSON halen. Of het klopt, controleert brouwer_recept_overnemen().
 * Geeft de reden terug als het niet klopt, anders nullptr. */
static const char *recept_overnemen(JsonDocument &doc) {
    JsonArrayConst stappen = doc["stappen"];
    JsonArrayConst hops = doc["hops"];
    if (stappen.size() > MAX_STAPPEN) return "aantal stappen";   // past niet in Recept
    if (hops.size() > MAX_HOPS) return "te veel hopgiften";

    Recept r;
    strlcpy(r.naam, doc["naam"] | "Recept", sizeof r.naam);
    r.kooktijd_min = doc["kooktijd"] | 0;
    r.spoelwater_l = doc["spoelwater"] | 0.0f;   // ontbreekt = niet bekend
    r.aantal_stappen = 0;
    for (JsonObjectConst s : stappen)
        r.stappen[r.aantal_stappen++] = { s["temp"] | 0, s["min"] | 0, 0 };
    r.aantal_mouten = 0;
    for (JsonVariantConst m : doc["mout"].as<JsonArrayConst>()) {
        if (r.aantal_mouten >= MAX_MOUT) break;   // de rest past niet op de pop-up
        strlcpy(r.mouten[r.aantal_mouten++], m | "", MOUT_NAAM);
    }
    r.aantal_hops = 0;
    for (JsonObjectConst h : hops) {
        HopGift &hop = r.hops[r.aantal_hops++];
        strlcpy(hop.naam, h["naam"] | "", sizeof hop.naam);
        hop.minuten = h["min"] | -1;
        hop.extra = h["extra"] | false;
    }
    return brouwer_recept_overnemen(r);
}

static void recept_ontvangen(JsonDocument &doc) {
    if (verbind_fase != 1 && verbind_fase != 2) return;   // niet om gevraagd
    ui_verbind_stap(1, VS_KLAAR);
    ui_verbind_stap(2, VS_KLAAR);
    ui_verbind_stap(3, VS_BEZIG);

    const char *reden = recept_overnemen(doc);
    JsonDocument antwoord;                         // de server laten weten of het recept klopt
    antwoord["nr"] = volgend_nr();
    antwoord["naam"] = reden ? "recept_fout" : "recept_ok";
    if (reden) antwoord["reden"] = reden;
    stuur_melding(antwoord);

    if (reden) {
        Serial.printf("[net] recept geweigerd: %s\n", reden);
        verbinden_mislukt(3);
        return;
    }
    Serial.printf("[net] recept ontvangen: %s\n", brouw.recept);
    ui_toon_schema();
    ui_selecteer_schema_rij(-1);
    ui_verbind_stap(3, VS_KLAAR);
    verbind_fase = 3;
    verbind_tijd = millis();
}

static void net_status_ontvangen(const char *status) {
    // Alleen voor de vinkjes op het verbindingsscherm. Het bolletje "MQTT
    // verbonden" volgt net/toestand, dat ook zonder Automatisch komt.
    bool nu_online = strcmp(status, "verbonden") == 0;
    if (verbind_fase == 1 && nu_online) {
        ui_verbind_stap(1, VS_KLAAR);
        ui_verbind_stap(2, VS_BEZIG);
        verbind_fase = 2;
    } else if ((verbind_fase == 1 || verbind_fase == 2) && strcmp(status, "fout") == 0) {
        verbinden_mislukt(verbind_fase);
    }
}

static void verbinden_volgen() {
    uint32_t verstreken = millis() - verbind_tijd;
    if (verbind_fase == 3) {
        if (verstreken > 1000) { verbind_fase = 0; ui_ga_naar(SCREEN_ID_SCHEMA); }
        return;
    }
    // Stap 1 (verbinden) mag hoogstens VERBIND_MAX_MS duren. In stap 2 wacht het
    // scherm zo lang als nodig tot iemand op de website het recept doorstuurt;
    // alleen als Niels ESP wegvalt, of met Annuleren, stopt het wachten.
    bool te_lang = verbind_fase == 1 && verstreken > VERBIND_MAX_MS;
    if (te_lang || (verstreken > 3000 && !contact())) {
        verbinden_mislukt(verbind_fase);
        JsonDocument leeg;
        leeg.to<JsonObject>();
        stuur(OND_NET_STOP, leeg);
    }
}

/* ---------------- starten vanaf de website ---------------- */

/* De website mag alleen starten als het scherm klaar staat: het recept van de
 * server staat op het schemascherm. Dan doen we hetzelfde als de knop Start
 * (die stuurt zelf de melding "start"). Anders melden we "start_fout". */
static void start_van_website() {
    const char *reden = NULL;
    if (brouw.fase != FASE_GEEN)                          reden = "er loopt al een brouwsessie";
    else if (ui_huidig_scherm() != SCREEN_ID_SCHEMA)      reden = "het scherm staat niet op het schema";
    else if (!brouw.automatisch || brouw.aantal_stappen == 0) reden = "er is geen recept van de server";
    if (reden) {
        Serial.printf("[net] start van de website geweigerd: %s\n", reden);
        net_meld_fout("start_fout", reden);
        return;
    }
    Serial.println("[net] start van de website");
    action_schema_start(NULL);
}

/* ---------------- stappen vanaf de website ---------------- */

static void opdracht_van_website(JsonDocument &doc) {
    const char *opdracht = doc["opdracht"] | "";
    const char *reden = brouwer_website_opdracht(opdracht);
    if (reden) Serial.printf("[net] opdracht %s van de website geweigerd: %s\n", opdracht, reden);
    else       Serial.printf("[net] opdracht %s van de website\n", opdracht);

    JsonDocument antwoord;
    antwoord["nr"] = volgend_nr();
    antwoord["naam"] = "opdracht";
    antwoord["opdracht"] = opdracht;
    antwoord["ok"] = reden == NULL;
    if (reden) antwoord["reden"] = reden;
    stuur_melding(antwoord);
}

/* ---------------- ontvangen ---------------- */

static void regel_verwerken(char *regel) {
    char *spatie = strchr(regel, ' ');
    const char *json = "{}";
    if (spatie) { *spatie = 0; json = spatie + 1; }
    const char *onderwerp = regel;

    JsonDocument doc;
    if (deserializeJson(doc, json)) return;    // geen geldige JSON: negeren

    if (strcmp(onderwerp, OND_TEMP) == 0) {
        if (!contact()) Serial.println("[uart] contact met Niels ESP");
        bool goed = doc["ok"] | false;
        overtemp = !goed && strcmp(doc["reden"] | "", "overtemperatuur") == 0;
        if (herstart_bezig) {
            if (millis() - herstart_tijd < HERSTART_NEGEER_MS) goed = false;
            else herstart_bezig = false;
        }
        if (goed) {
            slechte_metingen = 0;
            sensor_ok = true;
            temp = doc["temp"] | -127.0f;
        } else {
            // De laatste goede temperatuur blijft staan tot het er te veel zijn.
            // Overtemperatuur is geen storing: die telt meteen.
            slechte_metingen++;
            Serial.printf("[uart] slechte meting %d\n", slechte_metingen);
            if (overtemp || slechte_metingen >= SLECHTE_METINGEN_MAX) sensor_ok = false;
        }
        vermogen = doc["vermogen"] | 0;
        laatste_temp = millis();
        ooit_temp = true;
    } else if (strcmp(onderwerp, OND_NET_STATUS) == 0) {
        net_status_ontvangen(doc["status"] | "");
    } else if (strcmp(onderwerp, OND_RECEPT) == 0) {
        recept_ontvangen(doc);
    } else if (strcmp(onderwerp, OND_NET_TOESTAND) == 0) {
        toestand_ontvangen(doc);
    } else if (strcmp(onderwerp, OND_ACK) == 0) {
        if (doc["nr"].is<int>()) ack_ontvangen(doc["nr"]);
    } else if (strcmp(onderwerp, OND_BROUW_START) == 0) {
        start_van_website();
    } else if (strcmp(onderwerp, OND_BROUW_OPDRACHT) == 0) {
        opdracht_van_website(doc);
    }
    // onbekend onderwerp: negeren
}

static void lees_kabel() {
    static char regel[NIELS_MAX_REGEL + 1];
    static size_t len = 0;
    static bool te_lang = false;
    while (niels.available()) {
        char c = niels.read();
        if (c == '\r') continue;
        if (c == '\n') {
            regel[len] = 0;
            if (!te_lang && len > 0) regel_verwerken(regel);
            len = 0;
            te_lang = false;
        } else if (len < NIELS_MAX_REGEL) {
            regel[len++] = c;
        } else {
            te_lang = true;    // rest van de regel weggooien
        }
    }
}

/* ---------------- hw_* ---------------- */

void hw_init() {
    niels.end();                   // main.cpp heeft Serial al gestart
    niels.setRxBufferSize(2048);   // het recept is één lange regel
    niels.begin(NIELS_BAUD, SERIAL_8N1, PIN_NIELS_RX, PIN_NIELS_TX);
    volgnummer = (uint16_t)(esp_random() % 60000);   // zie volgend_nr
    kabel_ok = true;
    verslag_uit_flash();
}

void hw_tick() {
    if (!kabel_ok) return;
    lees_kabel();

    static uint32_t vorige_stuur = 0, vorige_status = 0;
    if (millis() - vorige_stuur >= STUUR_MS) {
        vorige_stuur = millis();
        stuur_stuur();
    }
    if (millis() - vorige_status >= STATUS_MS) {
        vorige_status = millis();
        stuur_status();
    }
    // net/toestand komt alleen als er iets verandert (geen hartslag). Het contact
    // met Niels ESP volgen we via ketel/temp (elke seconde).
    if (!contact()) {
        // Contact kwijt: wifi, MQTT en server als "uit" tonen; bij nieuw contact opnieuw vragen
        if (ooit_toestand) {
            ooit_toestand = false;
            niels_wifi = niels_mqtt = niels_server = niels_config = false;
            ui_toon_netwerk(false, false, false, false);
        }
    } else if (!ooit_toestand && millis() - vorige_vraag >= VRAAG_MS) {
        // Contact, maar nog geen net/toestand gezien (scherm net opgestart of
        // Niels ESP was weg): vraag de huidige toestand op
        vorige_vraag = millis();
        JsonDocument doc;
        doc.to<JsonObject>();
        stuur(OND_NET_VRAAG, doc);
    }
    if (zoemer_tot && (int32_t)(millis() - zoemer_tot) >= 0) hw_zoemer(ZOEMER_UIT);
    meldingen_herhalen();
    verslag_herhalen();
    if (verbind_fase) verbinden_volgen();
}

float hw_lees_temperatuur() {
    return hw_sensor_ok() ? temp : -127.0f;
}

int hw_regel_verwarming(float t, float doel) {
    // De PID-regelaar draait op Niels ESP (niels_esp/main/pid.c), met de
    // waarden uit Instellingen. Het scherm geeft alleen het doel door en
    // toont het vermogen dat Niels ESP terugmeldt.
    gewenst_doel = t <= -100 ? 0 : doel;
    return hw_sensor_ok() ? vermogen : 0;
}

void hw_pomp(bool aan) {
    Serial.printf("[hw] pomp %s\n", aan ? "AAN" : "UIT");
    gewenst_pomp = aan;
    stuur_stuur();
}

void hw_verwarming_uit() {
    Serial.println("[hw] verwarming UIT");
    gewenst_doel = 0;
    stuur_stuur();
}

void hw_zoemer(Zoemer soort) {
    const char *naam = soort == ZOEMER_ALARM ? "alarm" : soort == ZOEMER_MELDING ? "melding" : "uit";
    Serial.printf("[hw] zoemer: %s\n", naam);
    gewenst_zoemer = soort;
    zoemer_tot = 0;
    stuur_stuur();
}

void hw_zoemer_kort(int ms) {
    if (gewenst_zoemer != ZOEMER_UIT) return;   // er loopt al een melding of alarm: niet stoppen
    hw_zoemer(ZOEMER_MELDING);
    zoemer_tot = millis() + ms;
    if (!zoemer_tot) zoemer_tot = 1;
}

void hw_sensor_herstart() {
    Serial.println("[hw] sensor opnieuw opstarten (ketel/herstart)");
    sensor_ok = false;               // pas weer ok na een nieuwe meting
    herstart_bezig = true;
    herstart_tijd = millis();
    JsonDocument doc;
    doc.to<JsonObject>();
    stuur(OND_HERSTART, doc);
}

bool hw_sensor_ok() {
    return contact_voor_fout() && sensor_ok;
}

HwFout hw_fout() {
    if (!contact_voor_fout()) return HW_FOUT_GEEN_CONTACT;
    if (sensor_ok)  return HW_FOUT_GEEN;
    return overtemp ? HW_FOUT_OVERTEMP : HW_FOUT_SENSOR;
}

/* ---------------- net_* (Niels ESP praat met de server) ---------------- */

void net_verbind_server() {
    Serial.println("[net] recept vragen via Niels ESP");
    if (!kabel_ok) { verbinden_mislukt(1); return; }
    JsonDocument doc;               // leeg: Niels ESP gebruikt de broker uit zijn hotspot-formulier
    doc.to<JsonObject>();
    stuur(OND_NET_START, doc);
    verbind_fase = 1;
    verbind_tijd = millis();
}

void net_verbreek() {
    Serial.println("[net] verbinding verbroken");
    verbind_fase = 0;
    JsonDocument leeg;
    leeg.to<JsonObject>();
    stuur(OND_NET_STOP, leeg);
}

void net_meld(const char *gebeurtenis) {
    Serial.printf("[net] melding: %s\n", gebeurtenis);
    JsonDocument doc;
    doc["nr"] = volgend_nr();
    doc["naam"] = gebeurtenis;
    // extra gegevens voor de webapp, zie hoofdstuk 4 van het regelboekje
    if (strcmp(gebeurtenis, "volgende_stap") == 0) {
        doc["stap"] = brouw.actieve_stap + 1;
    } else if (strcmp(gebeurtenis, "hop_alarm") == 0 && brouw.hop_volgende < brouw.aantal_hops) {
        doc["hop"] = brouw.hops[brouw.hop_volgende].naam;
        if (brouw.hops[brouw.hop_volgende].extra) doc["extra"] = true;
    } else if (strcmp(gebeurtenis, "hop_toegevoegd") == 0 && brouw.hop_volgende > 0) {
        doc["hop"] = brouw.hops[brouw.hop_volgende - 1].naam;   // hop_volgende is al opgeschoven
        if (brouw.hops[brouw.hop_volgende - 1].extra) doc["extra"] = true;
    } else if (strcmp(gebeurtenis, "schema_gewijzigd") == 0) {
        // de webapp neemt het nieuwe maischschema over (zelfde namen als in het recept)
        JsonArray stappen = doc["stappen"].to<JsonArray>();
        for (int i = 0; i < brouw.aantal_stappen; i++) {
            JsonObject s = stappen.add<JsonObject>();
            s["temperature_c"] = brouw.stappen[i].temp;
            s["duration_min"] = brouw.stappen[i].minuten;
        }
    }
    stuur_melding(doc);
}

void net_meld_fout(const char *gebeurtenis, const char *reden) {
    Serial.printf("[net] melding: %s (%s)\n", gebeurtenis, reden);
    JsonDocument doc;
    doc["nr"] = volgend_nr();
    doc["naam"] = gebeurtenis;
    doc["reden"] = reden;
    stuur_melding(doc);
}

void net_modus(bool configuratie) {
    Serial.printf("[net] %s\n", configuratie ? "configuratiemodus" : "werkingsmodus");
    gewenst_config = configuratie;
    hotspot_gezien = wifi_weg_gezien = false;
    stuur_modus();
}

void net_meld_meting(const char *soort, int stap, float waarde) {
    bool ph = strcmp(soort, "ph") == 0;
    if (stap < 0) Serial.printf("[net] %s na het koken: %.3f\n", soort, waarde);
    else          Serial.printf("[net] %s stap %d: %.3f\n", soort, stap + 1, waarde);
    JsonDocument doc;
    doc["nr"] = volgend_nr();
    doc["naam"] = soort;
    if (stap < 0) doc["fase"] = "koken";      // na het koken
    else          doc["stap"] = stap + 1;
    doc[soort] = serialized(String(waarde, ph ? 2 : 3));
    stuur_melding(doc);
}

/* Brouwverslag: te lang voor een gewone melding, dus een eigen buffer.
 * Herhalen tot de ack komt (zoals een melding), maar langer volhouden. */

static void verslag_versturen() {
    niels.print(verslag_regel);
    niels.print('\n');
    verslag_tijd = millis();
    verslag_pogingen++;
}

static void verslag_herhalen() {
    if (!verslag_pogingen || millis() - verslag_tijd < VERSLAG_HERHAAL_MS) return;
    if (!contact()) { verslag_tijd = millis(); return; }   // zonder contact: wachten, niet tellen
    if (verslag_pogingen >= VERSLAG_POGINGEN) {
        Serial.printf("[uart] verslag %u kreeg geen ack (blijft in flash)\n", verslag_nr);
        verslag_pogingen = 0;
        return;
    }
    verslag_versturen();
}

void net_stuur_verslag(const char *json) {
    if (!kabel_ok || json[0] != '{') return;
    verslag_nr = volgend_nr();
    int n = snprintf(verslag_regel, sizeof verslag_regel, "%s {\"nr\":%u,%s",
                     OND_VERSLAG, verslag_nr, json + 1);
    if (n < 0 || n >= (int)sizeof verslag_regel) {
        Serial.println("[net] verslag te lang voor de kabel");
        verslag_pogingen = 0;
        return;
    }
    Serial.printf("[net] verslag (%d tekens)\n", n);
    verslag_bewaren(json);
    verslag_pogingen = 0;
    verslag_versturen();
}

/* Bij het opstarten: een verslag dat vorige keer niet aankwam opnieuw sturen */
static void verslag_uit_flash() {
    verslag_flash.begin("verslag", true);
    String oud = verslag_flash.getString("json", "");
    verslag_flash.end();
    if (oud.length() == 0) return;
    Serial.println("[net] verslag van de vorige sessie opnieuw sturen");
    net_stuur_verslag(oud.c_str());
}
