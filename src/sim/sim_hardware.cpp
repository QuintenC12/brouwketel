/*
 * sim_hardware.cpp - vervangt uart.cpp en instellingen.cpp in de simulator
 *
 * Speelt alleen de buitenwereld na:
 *  - een ketel die opwarmt naar de doeltemperatuur en daarna stabiel blijft
 *  - een server die na "Automatisch" verbindt en een demo-recept stuurt
 * Het brouwproces zelf (timers, stappen, hopalarmen) is de echte code uit
 * brouwproces.cpp, net zoals op de ESP32.
 */
#include <stdio.h>
#include <string.h>
#include <lvgl.h>
#include "ui/screens.h"
#include "brouwer.h"
#include "hardware.h"

/* ---------------- nep-ketel ---------------- */

static float ketel = 18.4f;

float hw_lees_temperatuur() { return ketel; }

/* Eén gesimuleerde seconde: opwarmen met 0,15 °C/s, daarna vasthouden */
int hw_regel_verwarming(float temp, float doel) {
    if (doel <= 0) {                       // verwarming uit: langzaam afkoelen
        if (ketel > 18.4f) ketel -= 0.02f;
        return 0;
    }
    if (temp < doel - 0.2f) { ketel += 0.15f; return 100; }
    ketel = doel >= 100 ? 99.9f : doel - 0.1f;
    return doel >= 100 ? 85 : 20;
}

void hw_init()                 { printf("[sim] gestart\n"); }
void hw_tick()                 { }
void hw_pomp(bool aan)         { printf("[hw] pomp %s\n", aan ? "AAN" : "UIT"); }
void hw_verwarming_uit()       { }
void hw_zoemer(Zoemer soort)   { printf("[hw] zoemer: %s\n", soort == ZOEMER_ALARM ? "alarm" : soort == ZOEMER_MELDING ? "melding" : "uit"); }
void hw_zoemer_kort(int ms)    { printf("[hw] zoemer: melding (%d ms)\n", ms); }
bool hw_sensor_ok()            { return true; }
HwFout hw_fout()               { return HW_FOUT_GEEN; }
void hw_sensor_herstart()      { printf("[hw] sensor opnieuw opstarten\n"); }
void instellingen_opslaan()    { printf("[cfg] opgeslagen: PID %.2f / %.3f / %.2f\n", brouw.pid_kp, brouw.pid_ki, brouw.pid_kd); }
void instellingen_laden()      {}
void net_meld(const char *g)   { printf("[net] melding: %s\n", g); }
void net_meld_fout(const char *g, const char *r) { printf("[net] melding: %s (%s)\n", g, r); }
void net_meld_meting(const char *soort, int stap, float w) { if (stap < 0) printf("[net] %s na het koken: %.3f\n", soort, w); else printf("[net] %s stap %d: %.3f\n", soort, stap + 1, w); }
void net_stuur_verslag(const char *json) { printf("[net] verslag: %s\n", json); }

/* Configuratiemodus: in de simulator gaan wifi, MQTT en server gewoon uit zolang de schakelaar aan staat */
void net_modus(bool configuratie) {
    printf("[net] %s\n", configuratie ? "configuratiemodus" : "werkingsmodus");
    ui_toon_netwerk(!configuratie, !configuratie, !configuratie, configuratie);
}

/* ---------------- nep-server ---------------- */

static int verbind_fase = 0;      // 0 = niet bezig, 1..4 = volgende stap in de reeks
static uint32_t verbind_tijd = 0;

void net_verbind_server() {
    printf("[net] recept vragen (broker %s:%u)\n", brouw.server_ip, brouw.server_poort);
    verbind_fase = 1;
    verbind_tijd = lv_tick_get();
}

void net_verbreek() {
    printf("[net] verbinding verbroken\n");
    verbind_fase = 0;
}

static void demo_recept() {
    strcpy(brouw.recept, "Demo Tripel - 20 L");
    brouw.aantal_stappen = 4;
    brouw.stappen[0] = { 52, 1, 0 };
    brouw.stappen[1] = { 63, 1, 0 };
    brouw.stappen[2] = { 72, 1, 0 };
    brouw.stappen[3] = { 78, 1, 0 };
    brouw.kooktijd_min = 40;
    brouw.spoelwater_l = 18.0f;
    brouw.aantal_hops = 8;                  // meer dan 5: de kooklijst scrolt
    brouw.hops[0] = { "Magnum - 25 g", 40 };
    brouw.hops[1] = { "Dextrose - 250 g", 40, true };
    brouw.hops[2] = { "Columbus - 15 g", 30 };
    brouw.hops[3] = { "Cascade - 30 g", 20 };
    brouw.hops[4] = { "Ierse mos - 5 g", 15, true };
    brouw.hops[5] = { "Saaz - 20 g", 10 };
    brouw.hops[6] = { "Koriander - 10 g", 5, true };
    brouw.hops[7] = { "Citra - 40 g", 0 };
    brouw.aantal_mouten = 3;
    strcpy(brouw.mouten[0], "5,5 kg Pilsmout");
    strcpy(brouw.mouten[1], "0,5 kg Carapils");
    strcpy(brouw.mouten[2], "0,3 kg Tarwemout");
    ui_toon_schema();
    ui_selecteer_schema_rij(-1);
    printf("[net] recept ontvangen\n");
}

/* Verbindingsreeks: elke stap draait even en krijgt dan een vinkje.
 * Tijden in ms sinds "Automatisch" werd ingedrukt. */
void sim_netwerk() {
    static bool gestart = false;
    if (!gestart) {                         // de nep-Niels heeft meteen wifi en MQTT
        gestart = true;
        strcpy(brouw.wifi_ssid, "projectnetwork5G");
        strcpy(brouw.server_ip, "192.168.0.10");
        brouw.server_poort = 1883;
        ui_toon_server();
        ui_toon_netwerk(true, true, true, false);
    }
    if (!verbind_fase) return;
    uint32_t verstreken = lv_tick_get() - verbind_tijd;
    if (verbind_fase == 1 && verstreken > 1500) {          // server bereikt
        ui_verbind_stap(1, VS_KLAAR);
        ui_verbind_stap(2, VS_BEZIG);
        verbind_fase = 2;
    } else if (verbind_fase == 2 && verstreken > 4500) {   // recept ontvangen
        demo_recept();
        ui_verbind_stap(2, VS_KLAAR);
        ui_verbind_stap(3, VS_BEZIG);
        verbind_fase = 3;
    } else if (verbind_fase == 3 && verstreken > 6000) {   // recept gecontroleerd
        ui_verbind_stap(3, VS_KLAAR);
        verbind_fase = 4;
    } else if (verbind_fase == 4 && verstreken > 7000) {   // even het laatste vinkje tonen
        verbind_fase = 0;
        ui_ga_naar(SCREEN_ID_SCHEMA);
    }
}
