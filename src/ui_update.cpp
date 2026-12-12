/*
 * ui_update.cpp - het scherm bijwerken
 *
 * Alles wat teksten, kleuren, zichtbaarheid en balken aanpast staat hier.
 * Kleuren zijn overgenomen uit het EEZ-ontwerp.
 */
#include <stdio.h>
#include <ctype.h>
#include <string.h>
#include "ui/screens.h"
#include "brouwer.h"
#include "hardware.h"

/* ---- Kleuren uit het ontwerp ---- */
#define KLEUR_ORANJE      0xf0a030
#define KLEUR_ORANJE_TXT  0xf6c46e
#define KLEUR_ORANJE_BG   0x3a2e17
#define KLEUR_EXTRA       0x2bb5a0   // extra's tijdens het koken (hop = oranje/wit)
#define KLEUR_EXTRA_TXT   0x6fd8c6
#define KLEUR_EXTRA_BG    0x173a35
#define KLEUR_GROEN       0x1f8a57
#define KLEUR_ROOD        0xc62f2f
#define KLEUR_RIJ_BG      0x1f242a
#define KLEUR_TXT         0xe8eaed
#define KLEUR_TXT_DONKER  0x15181c
#define KLEUR_TXT_GRIJS   0x7d868f
#define KLEUR_BALK_BG     0x2c333b
#define KLEUR_ONLINE      0x3fb950   // bolletjes: verbonden / klaar
#define KLEUR_OFFLINE     0xf85149   // bolletjes: niet verbonden / mislukt
#define KLEUR_FOUT_BG     0xc0392b   // kruisje op het verbindingsscherm
#define KLEUR_RAND        0x3a434d   // rand van een leeg bolletje

static void toon(lv_obj_t *obj, bool zichtbaar) {
    if (!obj) return;
    if (zichtbaar) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else           lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void bg(lv_obj_t *obj, uint32_t kleur)   { lv_obj_set_style_bg_color(obj, lv_color_hex(kleur), 0); }
static void txt(lv_obj_t *obj, uint32_t kleur)  { lv_obj_set_style_text_color(obj, lv_color_hex(kleur), 0); }

void tijd_tekst(char *buf, int n, uint32_t s) {
    snprintf(buf, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

/* ======================================================================
 * Navigatie
 * ====================================================================== */

static ScreensEnum scherm_huidig = SCREEN_ID_MAIN;
static ScreensEnum scherm_vorig  = SCREEN_ID_MAIN;

void ui_ga_naar(ScreensEnum scherm) {
    if (scherm == scherm_huidig) return;
    scherm_vorig  = scherm_huidig;
    scherm_huidig = scherm;
    loadScreen(scherm);
}

ScreensEnum ui_huidig_scherm() { return scherm_huidig; }
ScreensEnum ui_vorig_scherm()  { return scherm_vorig; }

/* ======================================================================
 * Zijbalk (6 schermen): modus, verbinding, temperatuur, verwarming, pomp
 * ====================================================================== */

struct Zijbalk {
    lv_obj_t *mode, *conn, *conn_dot, *temp, *target, *heat, *heat_bar, *pomp, *pomp_label;
};

static Zijbalk zijbalk(int i) {
    switch (i) {
    case 0: return { objects.mash_mode,   objects.mash_conn,   objects.mash_conn_dot,   objects.mash_temp,   objects.mash_target,   objects.mash_heat,   objects.mash_heat_bar,   objects.mash_pump,   objects.mash_pump_label };
    case 1: return { objects.mpause_mode, objects.mpause_conn, objects.mpause_conn_dot, objects.mpause_temp, objects.mpause_target, objects.mpause_heat, objects.mpause_heat_bar, objects.mpause_pump, objects.mpause_pump_label };
    case 2: return { objects.edit_mode,   objects.edit_conn,   objects.edit_conn_dot,   objects.edit_temp,   objects.edit_target,   objects.edit_heat,   objects.edit_heat_bar,   objects.edit_pump,   objects.edit_pump_label };
    case 3: return { objects.rinse_mode,  objects.rinse_conn,  objects.rinse_conn_dot,  objects.rinse_temp,  objects.rinse_target,  objects.rinse_heat,  objects.rinse_heat_bar,  objects.rinse_pump,  objects.rinse_pump_label };
    case 4: return { objects.boil_mode,   objects.boil_conn,   objects.boil_conn_dot,   objects.boil_temp,   objects.boil_target,   objects.boil_heat,   objects.boil_heat_bar,   objects.boil_pump,   objects.boil_pump_label };
    default:return { objects.err_mode,    objects.err_conn,    objects.err_conn_dot,    objects.err_temp,    objects.err_target,    objects.err_heat,    objects.err_heat_bar,    objects.err_pump,    objects.err_pump_label };
    }
}
#define AANTAL_ZIJBALKEN 6

void ui_toon_pomp() {
    for (int i = 0; i < AANTAL_ZIJBALKEN; i++) {
        Zijbalk z = zijbalk(i);
        lv_label_set_text(z.pomp_label, brouw.pomp_aan ? "AAN" : "UIT");
        bg(z.pomp, brouw.pomp_aan ? KLEUR_GROEN : KLEUR_ROOD);
    }
}

void ui_toon_modus() {
    for (int i = 0; i < AANTAL_ZIJBALKEN; i++)
        lv_label_set_text(zijbalk(i).mode, brouw.automatisch ? "Automatisch" : "Manueel");
}

void ui_toon_meting(float temp, float doel, int vermogen) {
    if (vermogen < 0) vermogen = 0;
    if (vermogen > 100) vermogen = 100;
    for (int i = 0; i < AANTAL_ZIJBALKEN - 1; i++) {   // sensorfout-scherm niet
        Zijbalk z = zijbalk(i);
        lv_label_set_text_fmt(z.temp, "%.1f °C", temp);
        if (doel > 0) lv_label_set_text_fmt(z.target, "%.1f °C", doel);
        else          lv_label_set_text(z.target, "-");
        lv_label_set_text_fmt(z.heat, "%d %%", vermogen);
        lv_bar_set_value(z.heat_bar, vermogen, LV_ANIM_OFF);
    }
    lv_label_set_text_fmt(objects.start_temp, "%.1f °C", temp);
}

/* Netwerk zoals Niels ESP het meldt in net/toestand.
 *  - Hoofdscherm: het wifi-teken is groen met wifi en grijs zonder. Het bolletje
 *    ernaast toont de server van de webapp: groen "Server verbonden" of rood
 *    "Server niet bereikbaar". De server meldt zich op de broker (brouwer/server/status).
 *  - Instellingen: een lijn voor wifi, MQTT-broker en server, elk met een bolletje.
 *  - Zijbalk: "Online" zodra de server bereikbaar is.
 * In de configuratiemodus staat de hotspot open: alles wordt oranje ("Setup").
 * Zo zie je waar het probleem zit: grijs wifi-teken = wifi, rood bolletje = broker of server. */
static void lijn(lv_obj_t *dot, lv_obj_t *label, bool ok, bool configuratie,
                 const char *tekst_ok, const char *tekst_nok, const char *tekst_setup) {
    uint32_t kleur = configuratie ? KLEUR_ORANJE : ok ? KLEUR_ONLINE : KLEUR_OFFLINE;
    if (dot) bg(dot, kleur);
    if (label) lv_label_set_text(label, configuratie ? tekst_setup : ok ? tekst_ok : tekst_nok);
}

void ui_toon_netwerk(bool wifi, bool mqtt, bool server, bool configuratie) {
    if (objects.wifi_logo) txt(objects.wifi_logo, configuratie ? KLEUR_ORANJE : wifi ? KLEUR_ONLINE : KLEUR_TXT_GRIJS);
    lijn(objects.start_conn_dot, objects.start_conn, server, configuratie, "Server verbonden", "Server niet bereikbaar", "Setup: hotspot open");
    lijn(objects.set_wifi_dot, objects.set_wifi, wifi, configuratie, "Verbonden", "Niet verbonden", "Hotspot open");
    lijn(objects.set_conn_dot, objects.set_conn, mqtt, configuratie, "Verbonden", "Niet verbonden", "Uit (setup)");
    lijn(objects.set_srv_dot, objects.set_srv, server, configuratie, "Bereikbaar", "Niet bereikbaar", "Uit (setup)");
    bool online = server && !configuratie;
    for (int i = 0; i < AANTAL_ZIJBALKEN; i++) {
        Zijbalk z = zijbalk(i);
        lv_label_set_text(z.conn, online ? "Online" : "Offline");
        bg(z.conn_dot, online ? KLEUR_ONLINE : KLEUR_OFFLINE);
    }
    if (objects.set_modus_label) lv_label_set_text(objects.set_modus_label, configuratie ? "Configuratie" : "Werking");
}

/* Server-IP en poort op Instellingen: alleen tonen, aanpassen gaat via de hotspot */
void ui_toon_server() {
    // Wifi-netwerk en MQTT-broker zoals Niels ESP ze meldt: alleen tonen
    if (objects.set_ssid_label) lv_label_set_text(objects.set_ssid_label, brouw.wifi_ssid[0] ? brouw.wifi_ssid : "-");
    if (!objects.set_broker_label) return;
    if (brouw.server_ip[0] && brouw.server_poort)
        lv_label_set_text_fmt(objects.set_broker_label, "%s : %u", brouw.server_ip, brouw.server_poort);
    else if (brouw.server_ip[0])
        lv_label_set_text(objects.set_broker_label, brouw.server_ip);
    else
        lv_label_set_text(objects.set_broker_label, "-");
}

void ui_zet_modus_schakelaar(bool configuratie) {
    if (!objects.set_modus) return;
    if (configuratie) lv_obj_add_state(objects.set_modus, LV_STATE_CHECKED);
    else              lv_obj_remove_state(objects.set_modus, LV_STATE_CHECKED);
}

/* ======================================================================
 * Maischschema: lijsten op het schema-, maisch- en pauzescherm
 * ====================================================================== */

struct Rij { lv_obj_t *rij, *naam, *temp, *tijd, *potlood, *edit, *sg, *ph; };

static Rij schema_rij(int i) {
    switch (i) {
    case 0:  return { objects.schema_row_1, objects.schema_row_1_name, objects.schema_row_1_temp, objects.schema_row_1_time, objects.schema_row_1_pencil, objects.schema_row_1_edit };
    case 1:  return { objects.schema_row_2, objects.schema_row_2_name, objects.schema_row_2_temp, objects.schema_row_2_time, objects.schema_row_2_pencil, objects.schema_row_2_edit };
    case 2:  return { objects.schema_row_3, objects.schema_row_3_name, objects.schema_row_3_temp, objects.schema_row_3_time, objects.schema_row_3_pencil, objects.schema_row_3_edit };
    default: return { objects.schema_row_4, objects.schema_row_4_name, objects.schema_row_4_temp, objects.schema_row_4_time, objects.schema_row_4_pencil, objects.schema_row_4_edit };
    }
}

static Rij pauze_rij(int i) {
    switch (i) {
    case 0:  return { objects.mpause_row_1, objects.mpause_row_1_name, objects.mpause_row_1_temp, objects.mpause_row_1_time, objects.mpause_row_1_pencil, objects.mpause_row_1_edit };
    case 1:  return { objects.mpause_row_2, objects.mpause_row_2_name, objects.mpause_row_2_temp, objects.mpause_row_2_time, objects.mpause_row_2_pencil, objects.mpause_row_2_edit };
    case 2:  return { objects.mpause_row_3, objects.mpause_row_3_name, objects.mpause_row_3_temp, objects.mpause_row_3_time, objects.mpause_row_3_pencil, objects.mpause_row_3_edit };
    default: return { objects.mpause_row_4, objects.mpause_row_4_name, objects.mpause_row_4_temp, objects.mpause_row_4_time, objects.mpause_row_4_pencil, objects.mpause_row_4_edit };
    }
}

static Rij maisch_rij(int i) {
    switch (i) {
    case 0:  return { objects.mash_row_1, objects.mash_row_1_name, objects.mash_row_1_temp, objects.mash_row_1_time, NULL, NULL, objects.mash_row_1_sg, objects.mash_row_1_ph };
    case 1:  return { objects.mash_row_2, objects.mash_row_2_name, objects.mash_row_2_temp, objects.mash_row_2_time, NULL, NULL, objects.mash_row_2_sg, objects.mash_row_2_ph };
    case 2:  return { objects.mash_row_3, objects.mash_row_3_name, objects.mash_row_3_temp, objects.mash_row_3_time, NULL, NULL, objects.mash_row_3_sg, objects.mash_row_3_ph };
    default: return { objects.mash_row_4, objects.mash_row_4_name, objects.mash_row_4_temp, objects.mash_row_4_time, NULL, NULL, objects.mash_row_4_sg, objects.mash_row_4_ph };
    }
}

static Rij spoel_rij(int i) {
    switch (i) {
    case 0:  return { objects.rinse_row_1, objects.rinse_row_1_name, objects.rinse_row_1_temp, objects.rinse_row_1_time, NULL, NULL, objects.rinse_row_1_sg, objects.rinse_row_1_ph };
    case 1:  return { objects.rinse_row_2, objects.rinse_row_2_name, objects.rinse_row_2_temp, objects.rinse_row_2_time, NULL, NULL, objects.rinse_row_2_sg, objects.rinse_row_2_ph };
    case 2:  return { objects.rinse_row_3, objects.rinse_row_3_name, objects.rinse_row_3_temp, objects.rinse_row_3_time, NULL, NULL, objects.rinse_row_3_sg, objects.rinse_row_3_ph };
    default: return { objects.rinse_row_4, objects.rinse_row_4_name, objects.rinse_row_4_temp, objects.rinse_row_4_time, NULL, NULL, objects.rinse_row_4_sg, objects.rinse_row_4_ph };
    }
}

static void vul_rij(Rij r, int i) {
    bool actief = i < brouw.aantal_stappen;
    toon(r.rij, actief);
    if (!actief) return;
    lv_label_set_text_fmt(r.naam, "Stap %d", i + 1);
    lv_label_set_text_fmt(r.temp, "%d °C", brouw.stappen[i].temp);
    lv_label_set_text_fmt(r.tijd, "%d min", brouw.stappen[i].minuten);
}

/* Geselecteerde rij: oranje rand + lichtere kleur (EEZ-stijl "checked"),
 * "Aanpassen"-knop in plaats van het potloodje */
static void selecteer(Rij (*rij)(int), int keuze) {
    for (int i = 0; i < MAX_STAPPEN; i++) {
        Rij r = rij(i);
        bool gekozen = (i == keuze);
        if (gekozen) lv_obj_add_state(r.rij, LV_STATE_CHECKED);
        else         lv_obj_remove_state(r.rij, LV_STATE_CHECKED);
        toon(r.edit, gekozen);
        toon(r.potlood, !gekozen);
    }
}

void ui_selecteer_schema_rij(int stap) { selecteer(schema_rij, stap); }
void ui_selecteer_pauze_rij(int stap)  { selecteer(pauze_rij, stap); }

/* SG: geselecteerde stap op het maisch- en spoelscherm (oranje rand) */
static int sg_keuze = -1;

int ui_sg_doelstap() {
    if (brouw.aantal_stappen == 0) return -1;
    if (sg_keuze >= 0 && sg_keuze < brouw.aantal_stappen) return sg_keuze;
    return brouw.actieve_stap < brouw.aantal_stappen ? brouw.actieve_stap : brouw.aantal_stappen - 1;
}

void ui_selecteer_sg_rij(int stap) {
    sg_keuze = stap;
    ui_toon_maischen();
}

void ui_toon_schema() {
    // Automatisch: schema van de server controleren. Manueel: zelf stappen toevoegen/verwijderen.
    bool semi = !brouw.automatisch;
    lv_label_set_text(objects.schema_title, semi ? "Manueel: maischstappen" : "Maischschema controleren");
    if (semi) lv_label_set_text_fmt(objects.schema_recipe, "Daarna koken %d min", brouw.kooktijd_min);
    else      lv_label_set_text(objects.schema_recipe, brouw.recept);
    toon(objects.schema_hint, !semi);
    toon(objects.schema_after, !semi);
    toon(objects.schema_add, semi && brouw.aantal_stappen < MAX_STAPPEN);
    toon(objects.schema_remove, semi && brouw.aantal_stappen > 1);

    for (int i = 0; i < MAX_STAPPEN; i++) {
        vul_rij(schema_rij(i), i);
        vul_rij(pauze_rij(i), i);
        vul_rij(spoel_rij(i), i);
        vul_rij(maisch_rij(i), i);
    }
    lv_label_set_text_fmt(objects.schema_after, "Daarna: spoelen, koken %d min, %d hopgiften",
                          brouw.kooktijd_min, brouw.aantal_hops);
    ui_toon_maischen();
}

/* ======================================================================
 * Maischen (automatisch en manueel)
 * ====================================================================== */

void ui_toon_maischen() {
    if (brouw.aantal_stappen == 0) return;
    int a = brouw.actieve_stap < brouw.aantal_stappen ? brouw.actieve_stap : brouw.aantal_stappen - 1;
    MaischStap &s = brouw.stappen[a];

    // Fase en timer
    bool wacht_mout = brouw.mout == MOUT_TOEVOEGEN || brouw.mout == MOUT_SLUITEN;
    if (brouw.gepauzeerd)    lv_label_set_text(objects.mash_phase, "Gepauzeerd");
    else if (wacht_mout)     lv_label_set_text(objects.mash_phase, "Wacht op de mout");
    else if (brouw.op_temp)  lv_label_set_text_fmt(objects.mash_phase, "Stabiel op %d °C", s.temp);
    else                     lv_label_set_text_fmt(objects.mash_phase, "Opwarmen naar %d °C", s.temp);

    char t[16];
    tijd_tekst(t, sizeof t, brouw.resterend_s);
    lv_label_set_text(objects.mash_timer, t);
    if (brouw.op_temp)  lv_label_set_text(objects.mash_timer_info_1, "resterend");
    else if (wacht_mout) lv_label_set_text(objects.mash_timer_info_1, "wacht op mout");
    else               lv_label_set_text_fmt(objects.mash_timer_info_1, "start bij %d °C", s.temp);

    // Rijen: klaar = grijs + doorstreept, bezig = oranje balk, nog te doen = wit
    // (maischscherm, pauzescherm en spoelscherm)
    for (int i = 0; i < brouw.aantal_stappen && i < MAX_STAPPEN; i++) {
        bool klaar = i < brouw.actieve_stap, bezig = i == brouw.actieve_stap;
        lv_text_decor_t lijn = klaar ? LV_TEXT_DECOR_STRIKETHROUGH : LV_TEXT_DECOR_NONE;

        char sg[12] = "", ph[12] = "";    // ingevuld = waarde, gestart = "-", later = leeg
        if (brouw.stappen[i].sg > 0) snprintf(sg, sizeof sg, "%.3f", brouw.stappen[i].sg);
        else if (i <= brouw.actieve_stap) strcpy(sg, "SG -");
        if (brouw.stappen[i].ph > 0) snprintf(ph, sizeof ph, "pH %.2f", brouw.stappen[i].ph);
        else if (i <= brouw.actieve_stap) strcpy(ph, "pH -");

        Rij lijsten[3] = { maisch_rij(i), spoel_rij(i), pauze_rij(i) };
        for (int l = 0; l < 3; l++) {
            Rij r = lijsten[l];
            uint32_t voor = klaar ? KLEUR_TXT_GRIJS : KLEUR_TXT;
            if (l == 0) {                 // maischscherm: lopende stap = oranje balk
                bg(r.rij, bezig ? KLEUR_ORANJE : KLEUR_RIJ_BG);
                if (bezig) voor = KLEUR_TXT_DONKER;
            }
            lv_obj_t *labels[5] = { r.naam, r.temp, r.tijd, r.sg, r.ph };
            for (int k = 0; k < 5; k++) {
                if (!labels[k]) continue;
                txt(labels[k], voor);
                lv_obj_set_style_text_decor(labels[k], lijn, 0);
            }
            if (r.sg) {
                lv_label_set_text(r.sg, sg);
                lv_obj_set_style_text_decor(r.sg, LV_TEXT_DECOR_NONE, 0);   // SG-waarde zelf niet doorstrepen
            }
            if (r.ph) {
                lv_label_set_text(r.ph, ph);
                lv_obj_set_style_text_decor(r.ph, LV_TEXT_DECOR_NONE, 0);
            }
            if (l < 2) {                  // selectie voor SG: oranje rand (wit op de oranje balk)
                if (i == sg_keuze) lv_obj_add_state(r.rij, LV_STATE_CHECKED);
                else               lv_obj_remove_state(r.rij, LV_STATE_CHECKED);
                lv_obj_set_style_border_color(r.rij, lv_color_hex(l == 0 && bezig ? KLEUR_TXT : KLEUR_ORANJE), LV_PART_MAIN | LV_STATE_CHECKED);
            }
        }
    }
    int doel = ui_sg_doelstap();
    lv_label_set_text_fmt(objects.mash_sg_label, "SG invullen - stap %d", doel + 1);
    lv_label_set_text_fmt(objects.rinse_sg_label, "SG invullen - stap %d", doel + 1);
    lv_label_set_text_fmt(objects.mash_ph_label, "pH invullen - stap %d", doel + 1);
    lv_label_set_text_fmt(objects.rinse_ph_label, "pH invullen - stap %d", doel + 1);

    // "Daarna"-regel met de resterende tijd van het hele maischschema
    uint32_t rest = brouw.resterend_s;
    for (int i = a + 1; i < brouw.aantal_stappen; i++) rest += brouw.stappen[i].minuten * 60;
    lv_label_set_text_fmt(objects.mash_next, "Spoelen over ca. %lu min",
                          (unsigned long)((rest + 59) / 60));
}

/* ======================================================================
 * Koken
 * ====================================================================== */

struct HopRij { lv_obj_t *rij, *naam, *tijd; };

static HopRij hop_rij(int i) {
    switch (i) {
    case 0:  return { objects.boil_hop_1,  objects.boil_hop_1_name,  objects.boil_hop_1_time };
    case 1:  return { objects.boil_hop_2,  objects.boil_hop_2_name,  objects.boil_hop_2_time };
    case 2:  return { objects.boil_hop_3,  objects.boil_hop_3_name,  objects.boil_hop_3_time };
    case 3:  return { objects.boil_hop_4,  objects.boil_hop_4_name,  objects.boil_hop_4_time };
    case 4:  return { objects.boil_hop_5,  objects.boil_hop_5_name,  objects.boil_hop_5_time };
    case 5:  return { objects.boil_hop_6,  objects.boil_hop_6_name,  objects.boil_hop_6_time };
    case 6:  return { objects.boil_hop_7,  objects.boil_hop_7_name,  objects.boil_hop_7_time };
    case 7:  return { objects.boil_hop_8,  objects.boil_hop_8_name,  objects.boil_hop_8_time };
    case 8:  return { objects.boil_hop_9,  objects.boil_hop_9_name,  objects.boil_hop_9_time };
    default: return { objects.boil_hop_10, objects.boil_hop_10_name, objects.boil_hop_10_time };
    }
}

static lv_obj_t *hop_balk[MAX_HOPS];      // voortgangsbalkje onderaan elke hoprij (boil_hop_N_bar)
static lv_obj_t *hop_streepje[MAX_HOPS];  // markering op de totale kookbalk (boil_hop_mark_N)

/* "Hop 2" of "Extra": hopgiften tellen apart, extra's hebben geen nummer */
static void gift_soort(char *buf, int n, int i) {
    if (brouw.hops[i].extra) { snprintf(buf, n, "Extra"); return; }
    int nr = 1;
    for (int k = 0; k < i; k++) if (!brouw.hops[k].extra) nr++;
    snprintf(buf, n, "Hop %d", nr);
}

/* Moment (seconden sinds start koken) waarop hop i toegevoegd moet worden */
static int32_t hop_moment(int i) {
    return (int32_t)brouw.kooktijd_min * 60 - brouw.hops[i].minuten * 60;
}

void ui_toon_koken() {
    int32_t totaal   = brouw.kooktijd_min * 60;
    int32_t verlopen = totaal - (int32_t)brouw.resterend_s;
    char t[16];

    // Bovenaan: fase, totale timer en balk
    if (brouw.gepauzeerd)    lv_label_set_text(objects.boil_phase, "Gepauzeerd");
    else if (brouw.op_temp)  lv_label_set_text_fmt(objects.boil_phase, "Kookt - %d min totaal", brouw.kooktijd_min);
    else                     lv_label_set_text(objects.boil_phase, "Opwarmen tot kookpunt");
    tijd_tekst(t, sizeof t, brouw.resterend_s);
    lv_label_set_text(objects.boil_timer, t);
    lv_label_set_text(objects.boil_timer_info, brouw.op_temp ? "resterend" : "start bij kookpunt");
    lv_bar_set_value(objects.boil_bar, totaal > 0 ? verlopen * 100 / totaal : 0, LV_ANIM_OFF);
    lv_label_set_text(objects.boil_pause_label, brouw.gepauzeerd ? "HERVAT" : "PAUZE");

    // Markeringen op de kookbalk: wanneer elke hop erin moet
    // positie zoals ingesteld in EEZ (de echte layout is bij het opstarten nog niet berekend)
    int32_t bx = lv_obj_get_style_x(objects.boil_bar, 0), bw = lv_obj_get_style_width(objects.boil_bar, 0);
    for (int i = 0; i < MAX_HOPS; i++) {
        bool zichtbaar = i < brouw.aantal_hops && totaal > 0;
        toon(hop_streepje[i], zichtbaar);
        if (!zichtbaar) continue;
        lv_obj_set_x(hop_streepje[i], bx + hop_moment(i) * bw / totaal - 1);
        bg(hop_streepje[i], i < brouw.hop_volgende ? KLEUR_TXT_GRIJS : brouw.hops[i].extra ? KLEUR_EXTRA : KLEUR_TXT);
    }

    // Kaart "volgende toevoeging": oranje voor hop, groenblauw voor een extra
    int v = brouw.hop_volgende;
    bool v_extra = v < brouw.aantal_hops && brouw.hops[v].extra;
    lv_obj_t *kaart = lv_obj_get_parent(objects.boil_next_hop);
    bg(kaart, v_extra ? KLEUR_EXTRA_BG : KLEUR_ORANJE_BG);
    for (uint32_t k = 0; k < lv_obj_get_child_count(kaart); k++)   // alle teksten op de kaart
        txt(lv_obj_get_child(kaart, k), v_extra ? KLEUR_EXTRA_TXT : KLEUR_ORANJE_TXT);
    if (v < brouw.aantal_hops) {
        char soort[16];
        gift_soort(soort, sizeof soort, v);
        if (brouw.hops[v].naam[0]) lv_label_set_text_fmt(objects.boil_next_hop, "%s - %s", soort, brouw.hops[v].naam);
        else                       lv_label_set_text(objects.boil_next_hop, soort);
        int32_t tot = (int32_t)brouw.resterend_s - brouw.hops[v].minuten * 60;
        if (tot < 0) tot = 0;
        tijd_tekst(t, sizeof t, tot);
        lv_label_set_text(objects.boil_next_time, brouw.hop_alarm_actief ? "NU" : t);
        lv_label_set_text(objects.boil_next_info, brouw.hop_alarm_actief ? "toevoegen" : "tot toevoegen");
    } else {
        bool extras = false;
        for (int i = 0; i < brouw.aantal_hops; i++) extras |= brouw.hops[i].extra;
        lv_label_set_text(objects.boil_next_hop, !brouw.aantal_hops ? "Geen hopschema" : extras ? "Alles toegevoegd" : "Alle hop toegevoegd");
        lv_label_set_text(objects.boil_next_time, "");
        lv_label_set_text(objects.boil_next_info, "");
    }

    // De volgende gift in beeld scrollen (alleen als die verandert, zodat je zelf kunt scrollen)
    static int vorige_v = -1;
    if (v != vorige_v && v < brouw.aantal_hops) lv_obj_scroll_to_view(hop_rij(v).rij, LV_ANIM_ON);
    if (v != vorige_v && v == 0) lv_obj_scroll_to_y(objects.boil_hop_list, 0, LV_ANIM_OFF);
    vorige_v = v;

    // Hoplijst: toegevoegd = grijs, volgende = oranje met voortgangsbalkje, later = wit
    for (int i = 0; i < MAX_HOPS; i++) {
        HopRij r = hop_rij(i);
        bool zichtbaar = i < brouw.aantal_hops;
        toon(r.rij, zichtbaar);
        toon(hop_balk[i], zichtbaar && i == v);
        if (!zichtbaar) continue;

        char soort[16];
        gift_soort(soort, sizeof soort, i);
        if (brouw.hops[i].extra && brouw.hops[i].naam[0])   // extra: de naam zelf, bv. "Koriander - 10 g"
            lv_label_set_text_fmt(r.naam, "Extra: %s", brouw.hops[i].naam);
        else
            lv_label_set_text_fmt(r.naam, "%s - %d min kooktijd", soort, brouw.hops[i].minuten);
        if (i < v) lv_label_set_text(r.tijd, "toegevoegd");
        else       lv_label_set_text_fmt(r.tijd, "bij nog %d:00", brouw.hops[i].minuten);

        // hop: wit, volgende oranje; extra: groenblauw, volgende donker groenblauw
        bool ex = brouw.hops[i].extra;
        uint32_t achter = KLEUR_RIJ_BG, voor = ex ? KLEUR_EXTRA_TXT : KLEUR_TXT;
        if (i < v)       voor = KLEUR_TXT_GRIJS;
        else if (i == v) { achter = ex ? KLEUR_EXTRA_BG : KLEUR_ORANJE_BG; voor = ex ? KLEUR_EXTRA_TXT : KLEUR_ORANJE_TXT; }
        bg(r.rij, achter);
        txt(r.naam, voor); txt(r.tijd, voor);

        lv_obj_set_style_bg_color(hop_balk[i], lv_color_hex(ex ? KLEUR_EXTRA : KLEUR_ORANJE), LV_PART_INDICATOR);
        if (i == v) {   // balkje: van vorige hop (of start) tot deze hop
            int32_t van = i > 0 ? hop_moment(i - 1) : 0, tot = hop_moment(i);
            int pct = tot > van ? (verlopen - van) * 100 / (tot - van) : 100;
            if (!brouw.op_temp) pct = 0;
            lv_bar_set_value(hop_balk[i], pct < 0 ? 0 : (pct > 100 ? 100 : pct), LV_ANIM_OFF);
        }
    }
}

/* ======================================================================
 * Overzicht van het koken (automatisch), boven het spoelscherm:
 * kooktijd en alle hop en extra's in volgorde, met "Terug" en "Start koken"
 * ====================================================================== */

static HopRij kook_rij(int i) {
    switch (i) {
    case 0:  return { objects.rinse_kook_1,  objects.rinse_kook_1_name,  objects.rinse_kook_1_time };
    case 1:  return { objects.rinse_kook_2,  objects.rinse_kook_2_name,  objects.rinse_kook_2_time };
    case 2:  return { objects.rinse_kook_3,  objects.rinse_kook_3_name,  objects.rinse_kook_3_time };
    case 3:  return { objects.rinse_kook_4,  objects.rinse_kook_4_name,  objects.rinse_kook_4_time };
    case 4:  return { objects.rinse_kook_5,  objects.rinse_kook_5_name,  objects.rinse_kook_5_time };
    case 5:  return { objects.rinse_kook_6,  objects.rinse_kook_6_name,  objects.rinse_kook_6_time };
    case 6:  return { objects.rinse_kook_7,  objects.rinse_kook_7_name,  objects.rinse_kook_7_time };
    case 7:  return { objects.rinse_kook_8,  objects.rinse_kook_8_name,  objects.rinse_kook_8_time };
    case 8:  return { objects.rinse_kook_9,  objects.rinse_kook_9_name,  objects.rinse_kook_9_time };
    default: return { objects.rinse_kook_10, objects.rinse_kook_10_name, objects.rinse_kook_10_time };
    }
}

/* Spoelscherm: de hoeveelheid spoelwater uit het recept, groot onder de titel */
void ui_toon_spoelwater() {
    if (brouw.spoelwater_l > 0) {
        char l[16];
        snprintf(l, sizeof l, "%.1f", brouw.spoelwater_l);
        for (char *c = l; *c; c++) if (*c == '.') *c = ',';   // 18,0 L
        lv_label_set_text_fmt(objects.rinse_info, "Spoel met %s L water", l);
        lv_obj_set_style_text_font(objects.rinse_info, &lv_font_montserrat_20, 0);
        txt(objects.rinse_info, KLEUR_TXT);
    } else {
        lv_label_set_text(objects.rinse_info, "Maischen klaar - alle stappen voltooid");
        lv_obj_set_style_text_font(objects.rinse_info, &lv_font_montserrat_14, 0);
        txt(objects.rinse_info, 0x2fa36b);
    }
}

void ui_toon_kookoverzicht(bool zichtbaar) {
    toon(objects.rinse_kook, zichtbaar);
    if (!zichtbaar) return;
    lv_obj_move_foreground(objects.rinse_kook);

    int hop = 0, extra = 0;
    for (int i = 0; i < brouw.aantal_hops; i++) (brouw.hops[i].extra ? extra : hop)++;
    lv_label_set_text_fmt(objects.rinse_kook_title, "Koken - %d min", brouw.kooktijd_min);
    if (hop + extra == 0)
        lv_label_set_text(objects.rinse_kook_info, "Geen hop of extra's in dit recept");
    else
        lv_label_set_text_fmt(objects.rinse_kook_info, "%d %s en %d extra%s - controleer en start",
                              hop, hop == 1 ? "hopgift" : "hopgiften", extra, extra == 1 ? "" : "'s");

    for (int i = 0; i < MAX_HOPS; i++) {
        HopRij r = kook_rij(i);
        bool z = i < brouw.aantal_hops;
        toon(r.rij, z);
        if (!z) continue;
        HopGift &h = brouw.hops[i];
        char soort[16];
        gift_soort(soort, sizeof soort, i);
        if (h.extra) lv_label_set_text_fmt(r.naam, "Extra: %s", h.naam[0] ? h.naam : "-");
        else if (h.naam[0]) lv_label_set_text_fmt(r.naam, "%s - %s", soort, h.naam);
        else lv_label_set_text(r.naam, soort);
        if (h.minuten >= brouw.kooktijd_min) lv_label_set_text(r.tijd, "bij de start");
        else                                 lv_label_set_text_fmt(r.tijd, "bij nog %d min", h.minuten);
        bg(r.rij, KLEUR_RIJ_BG);
        for (uint32_t k = 0; k < lv_obj_get_child_count(r.rij); k++) {   // geen voortgangsbalkje in het overzicht
            lv_obj_t *kind = lv_obj_get_child(r.rij, k);
            if (lv_obj_check_type(kind, &lv_bar_class)) toon(kind, false);
        }
        txt(r.naam, h.extra ? KLEUR_EXTRA_TXT : KLEUR_TXT);
        txt(r.tijd, h.extra ? KLEUR_EXTRA_TXT : KLEUR_TXT);
    }
    lv_obj_scroll_to_y(objects.rinse_kook_list, 0, LV_ANIM_OFF);
}

/* ======================================================================
 * Kookschema (manueel): kooktijd en hopgiften instellen voor het koken
 * ====================================================================== */

void ui_toon_kookschema() {
    lv_label_set_text_fmt(objects.kook_tijd, "%d min", brouw.kooktijd_min);
    lv_obj_t *rij[MAN_MAX_HOPS]  = { objects.kook_hop_1, objects.kook_hop_2, objects.kook_hop_3, objects.kook_hop_4, objects.kook_hop_5 };
    lv_obj_t *tijd[MAN_MAX_HOPS] = { objects.kook_hop_1_time, objects.kook_hop_2_time, objects.kook_hop_3_time, objects.kook_hop_4_time, objects.kook_hop_5_time };
    for (int i = 0; i < MAN_MAX_HOPS; i++) {
        toon(rij[i], i < brouw.aantal_hops);
        if (i < brouw.aantal_hops) lv_label_set_text_fmt(tijd[i], "bij nog %d min", brouw.hops[i].minuten);
    }
    toon(objects.kook_leeg, brouw.aantal_hops == 0);
    toon(objects.kook_add, brouw.aantal_hops < MAN_MAX_HOPS);
    toon(objects.kook_remove, brouw.aantal_hops > 0);
}

/* ======================================================================
 * Alarmen en meldingen
 * ====================================================================== */

/* Foutscherm: de tekst hangt af van de oorzaak. Geen contact met Niels ESP
 * is iets anders dan een kapotte PT100, en vraagt om een andere controle.
 * Titel, uitleg en tip hebben geen naam in EEZ: obj94, obj95 en obj96. */
static HwFout getoonde_fout = HW_FOUT_GEEN;

void ui_ververs_sensorfout() {
    HwFout f = hw_fout();
    if (f == HW_FOUT_GEEN || f == getoonde_fout) return;   // weer ok: laatste oorzaak laten staan
    getoonde_fout = f;
    lv_label_set_text(objects.err_target, f == HW_FOUT_GEEN_CONTACT ? "geen contact"
                                        : f == HW_FOUT_OVERTEMP     ? "te warm" : "sensorfout");
    switch (f) {
    case HW_FOUT_GEEN_CONTACT:
        lv_label_set_text(objects.obj94, "Geen contact met de regelaar");
        lv_label_set_text(objects.obj95, "Het scherm krijgt geen berichten meer van de regelaar (Niels ESP). "
                                         "Die zet de verwarming en de pomp zelf uit.");
        lv_label_set_text(objects.obj96, "Controleer de kabel tussen het scherm en de regelaar, en of de regelaar "
                                         "stroom heeft. De sessie is gepauzeerd en kan hervat worden zodra het contact terug is.");
        break;
    case HW_FOUT_OVERTEMP:
        lv_label_set_text(objects.obj94, "Te warm");
        lv_label_set_text(objects.obj95, "De ketel kwam boven de maximumtemperatuur. De regelaar heeft de "
                                         "verwarming vergrendeld.");
        lv_label_set_text(objects.obj96, "Laat de ketel afkoelen en druk dan op Opnieuw proberen. "
                                         "De sessie is gepauzeerd en kan daarna hervat worden.");
        break;
    default:
        lv_label_set_text(objects.obj94, "Sensorfout");
        lv_label_set_text(objects.obj95, "De temperatuursensor geeft geen geldige waarde. Verwarming en pomp "
                                         "zijn uit veiligheid uitgeschakeld.");
        lv_label_set_text(objects.obj96, "Controleer de kabel en de aansluiting van de sensor. De sessie is "
                                         "gepauzeerd en kan hervat worden zodra de sensor weer werkt.");
        break;
    }
}

void ui_toon_sensorfout(float laatste) {
    getoonde_fout = HW_FOUT_GEEN;
    ui_ververs_sensorfout();
    if (laatste > -100) lv_label_set_text_fmt(objects.err_last, "Laatste meting: %.1f °C", laatste);
    else                lv_label_set_text(objects.err_last, hw_fout() == HW_FOUT_GEEN_CONTACT
                                                            ? "Geen meting ontvangen" : "Geen geldige meting");
    ui_ga_naar(SCREEN_ID_SENSOR_FOUT);
}

/* Kleur van een melding (donkere kaart): rand, icoon, bovenschrift en knop.
 * De knop van de hopmelding heeft geen naam in EEZ: obj86 (knop) en obj87 (tekst). */
static void melding_kleur(lv_obj_t *kaart, lv_obj_t *icoon, lv_obj_t *icoon_tekst,
                          lv_obj_t *bovenschrift, lv_obj_t *knop, uint32_t kleur) {
    lv_obj_set_style_border_color(kaart, lv_color_hex(kleur), 0);
    lv_obj_set_style_bg_color(icoon, lv_color_hex(kleur), 0);
    lv_obj_set_style_border_color(icoon, lv_color_hex(kleur), 0);
    lv_obj_set_style_text_color(icoon_tekst, lv_color_hex(kleur), 0);
    lv_obj_set_style_text_color(bovenschrift, lv_color_hex(kleur), 0);
    lv_obj_set_style_bg_color(knop, lv_color_hex(kleur), 0);
}

void ui_toon_hop_alarm(bool zichtbaar) {
    if (zichtbaar && brouw.hop_volgende < brouw.aantal_hops) {
        HopGift &h = brouw.hops[brouw.hop_volgende];
        char soort[16], bovenschrift[32], info[64];
        gift_soort(soort, sizeof soort, brouw.hop_volgende);          // "Hop 4" of "Extra"
        snprintf(bovenschrift, sizeof bovenschrift, "KOKEN - %s", soort);
        for (char *c = bovenschrift; *c; c++) *c = toupper((unsigned char)*c);
        lv_label_set_text(objects.boil_alarm_kicker, bovenschrift);
        lv_label_set_text(objects.boil_alarm_title, h.extra ? "Extra toevoegen" : "Hop toevoegen");
        lv_label_set_text(objects.boil_alarm_text, h.naam[0] ? h.naam : soort);
        snprintf(info, sizeof info, "Nog %d:00 kooktijd - timer loopt door", h.minuten);
        lv_label_set_text(objects.boil_alarm_sub, info);
        melding_kleur(objects.boil_alarm_card, objects.boil_alarm_icon, objects.boil_alarm_icon_label,
                      objects.boil_alarm_kicker, objects.obj86, h.extra ? KLEUR_EXTRA : KLEUR_ORANJE);
        // Lange naam over twee regels: de onderregel schuift mee
        lv_obj_update_layout(objects.boil_alarm_text);
        lv_obj_set_y(objects.boil_alarm_sub, lv_obj_get_y(objects.boil_alarm_text) +
                                             lv_obj_get_height(objects.boil_alarm_text) + 8);
        lv_obj_move_foreground(objects.boil_hop_alarm);   // boven de scheidingslijn
    }
    toon(objects.boil_hop_alarm, zichtbaar);
}

/* Pop-up op het maischscherm bij het begin van stap 1 (zie MoutStap in brouwer.h) */
void ui_toon_mout() {
    bool zichtbaar = brouw.fase == FASE_MAISCHEN &&
                     (brouw.mout == MOUT_TOEVOEGEN || brouw.mout == MOUT_SLUITEN);
    if (zichtbaar && brouw.aantal_stappen > 0) {
        int temp = brouw.stappen[0].temp;
        if (brouw.mout == MOUT_TOEVOEGEN) {
            lv_label_set_text_fmt(objects.mash_mout_kicker, "MAISCHEN - STAP 1 OP %d °C", temp);
            lv_label_set_text(objects.mash_mout_title, "Mout toevoegen");
            if (brouw.aantal_mouten > 0) {   // de mout uit het recept, één per regel
                lv_label_set_text(objects.mash_mout_text, "Voeg toe en roer goed:");
                char lijst[MAX_MOUT * (MOUT_NAAM + 4)] = "";
                for (int i = 0; i < brouw.aantal_mouten; i++) {
                    if (i) strcat(lijst, "\n");
                    strcat(lijst, brouw.mouten[i]);
                }
                lv_label_set_text(objects.mash_mout_sub, lijst);
            } else {
                lv_label_set_text_fmt(objects.mash_mout_text, "Ketel staat op %d °C (stap 1)", temp);
                lv_label_set_text(objects.mash_mout_sub, "Voeg de mout toe volgens het recept en roer goed. "
                                                         "De timer van stap 1 loopt nog niet.");
            }
            lv_label_set_text(objects.mash_mout_btn_label, "Mout toegevoegd");
        } else {
            lv_label_set_text(objects.mash_mout_kicker, "MAISCHEN - STAP 1");
            lv_label_set_text(objects.mash_mout_title, "Ketel sluiten");
            lv_label_set_text(objects.mash_mout_text, "Sluit de ketel en sluit de pomp aan");
            lv_label_set_text_fmt(objects.mash_mout_sub, "Breng de retour van de pomp aan. Met Start maischen "
                                  "gaat de pomp aan en loopt de timer van stap 1 (%d min).", brouw.stappen[0].minuten);
            lv_label_set_text(objects.mash_mout_btn_label, "Start maischen");
        }
        lv_obj_move_foreground(objects.mash_mout_popup);
    }
    toon(objects.mash_mout_popup, zichtbaar);
}

/* ======================================================================
 * Verbindingsscherm: bolletje / spinner / vinkje per stap
 * ====================================================================== */

struct VerbindStapUI { lv_obj_t *bol, *teken, *spinner, *tekst; };
static VerbindStapUI vstap[3];

static const char *VSTAP_BEZIG[3] = { "Verbinden met server...", "Wachten op maischschema...", "Schema laden..." };
static const char *VSTAP_KLAAR[3] = { "Verbonden met server", "Maischschema ontvangen", "Schema klaar om te starten" };

void ui_verbind_stap(int stap, VerbindToestand t) {
    if (stap < 1 || stap > 3) return;
    VerbindStapUI &s = vstap[stap - 1];

    toon(s.spinner, t == VS_BEZIG);
    toon(s.bol, t != VS_BEZIG);

    uint32_t kleur = KLEUR_RIJ_BG, rand = 2;        // leeg bolletje
    const char *teken = "";
    if (t == VS_KLAAR) { kleur = KLEUR_GROEN; rand = 0; teken = LV_SYMBOL_OK; }
    if (t == VS_FOUT)  { kleur = KLEUR_FOUT_BG; rand = 0; teken = LV_SYMBOL_CLOSE; }
    bg(s.bol, kleur);
    lv_obj_set_style_bg_opa(s.bol, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s.bol, rand, 0);
    lv_obj_set_style_border_color(s.bol, lv_color_hex(KLEUR_RAND), 0);
    lv_label_set_text(s.teken, teken);

    lv_label_set_text(s.tekst, t == VS_KLAAR ? VSTAP_KLAAR[stap - 1] : VSTAP_BEZIG[stap - 1]);
    if (stap == 3) lv_obj_set_y(s.tekst, 19);   // stap 3 heeft geen subregel

    const char *status = "Bezig...";
    uint32_t stip = KLEUR_ORANJE;
    if (t == VS_FOUT)                    { status = "Mislukt"; stip = KLEUR_OFFLINE; }
    else if (stap == 3 && t == VS_KLAAR) { status = "Klaar";   stip = KLEUR_ONLINE; }
    lv_label_set_text(objects.conn_status, status);
    bg(objects.conn_status_dot, stip);
}

/* ======================================================================
 * Koppelingen met de EEZ-objecten (één keer, na ui_init)
 *
 * Alle widgets (spinners, vinkjes, hopbalkjes, markeringen, de knop
 * "Naar spoelen") staan nu in het EEZ-ontwerp; hier worden ze alleen
 * in de lijsten gezet die de code hierboven gebruikt.
 * ====================================================================== */

void ui_init_extra() {
    vstap[0] = { objects.conn_step1_icon, objects.conn_step1_mark, objects.conn_step1_spinner, objects.conn_step1_text };
    vstap[1] = { objects.conn_step2_icon, objects.conn_step2_mark, objects.conn_step2_spinner, objects.conn_step2_text };
    vstap[2] = { objects.conn_step3_icon, objects.conn_step3_mark, objects.conn_step3_spinner, objects.conn_step3_text };

    lv_obj_t *balk[MAX_HOPS]  = { objects.boil_hop_1_bar, objects.boil_hop_2_bar, objects.boil_hop_3_bar, objects.boil_hop_4_bar, objects.boil_hop_5_bar,
                                  objects.boil_hop_6_bar, objects.boil_hop_7_bar, objects.boil_hop_8_bar, objects.boil_hop_9_bar, objects.boil_hop_10_bar };
    lv_obj_t *mark[MAX_HOPS]  = { objects.boil_hop_mark_1, objects.boil_hop_mark_2, objects.boil_hop_mark_3, objects.boil_hop_mark_4, objects.boil_hop_mark_5,
                                  objects.boil_hop_mark_6, objects.boil_hop_mark_7, objects.boil_hop_mark_8, objects.boil_hop_mark_9, objects.boil_hop_mark_10 };
    for (int i = 0; i < MAX_HOPS; i++) {
        hop_balk[i] = balk[i];
        hop_streepje[i] = mark[i];
    }
    // Lijst met hop en extra's: verticaal scrollen. De scrollbalk staat er altijd
    // als er meer giften zijn dan er passen (5), zodat je ziet dat er meer is.
    lv_obj_set_scroll_dir(objects.boil_hop_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(objects.boil_hop_list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_width(objects.boil_hop_list, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(objects.boil_hop_list, 0, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(objects.boil_hop_list, lv_color_hex(KLEUR_TXT_GRIJS), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(objects.boil_hop_list, LV_OPA_COVER, LV_PART_SCROLLBAR);
    // Zelfde lijst in het kookoverzicht op het spoelscherm
    lv_obj_t *kl = objects.rinse_kook_list;
    lv_obj_set_scroll_dir(kl, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(kl, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_width(kl, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(kl, 0, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(kl, lv_color_hex(KLEUR_TXT_GRIJS), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(kl, LV_OPA_COVER, LV_PART_SCROLLBAR);
}
