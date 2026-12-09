/*
 * hardware.h - koppeling met de echte wereld
 *
 * Op de ESP32 staan deze functies in uart.cpp (alles gaat via Niels ESP) en
 * instellingen.cpp, in de simulator in sim/sim_hardware.cpp. De rest van de
 * code weet niet welke van de twee draait.
 */
#pragma once

void  hw_init();
void  hw_tick();                                 // elke loop: berichten met Niels ESP (UART) lezen en sturen

float hw_lees_temperatuur();                     // in °C; <= -100 betekent sensorfout
int   hw_regel_verwarming(float temp, float doel); // geeft het doel door aan Niels ESP (die doet de PID), geeft het gemelde vermogen in %
void  hw_pomp(bool aan);
void  hw_verwarming_uit();
/* Zoemer: het scherm zegt alleen wat voor geluid (gaat mee in brouw/stuur).
 * Hoe het klinkt, beslist Niels ESP; het blijft gaan tot ZOEMER_UIT. */
enum Zoemer { ZOEMER_UIT, ZOEMER_MELDING, ZOEMER_ALARM };
void  hw_zoemer(Zoemer soort);                   // bijv. hop toevoegen = melding, sensorfout = alarm
void  hw_zoemer_kort(int ms);                    // melding die na ms vanzelf stopt (bijv. einde van een maischstap)
enum HwFout { HW_FOUT_GEEN, HW_FOUT_SENSOR, HW_FOUT_GEEN_CONTACT, HW_FOUT_OVERTEMP };
HwFout hw_fout();                                // waarom hw_sensor_ok() false is
bool  hw_sensor_ok();                            // true als de temperatuursensor weer reageert
void  hw_sensor_herstart();                      // "Opnieuw proberen": Niels ESP start sensor, verwarming en pomp opnieuw op;
                                                 // hw_sensor_ok() is pas weer true na een nieuwe meting met ok:true

void  net_verbind_server();                      // verbinding maken, wachten op maischschema
void  net_verbreek();
void  net_meld(const char *gebeurtenis);         // bijv. "start", "pauze", "stop", "hop", ...
void  net_meld_fout(const char *gebeurtenis, const char *reden);   // melding met een reden, bijv. "start_fout"
void  net_meld_meting(const char *soort, int stap, float waarde);   // soort "sg" of "ph"; stap 0 = stap 1, -1 = na het koken
void  net_stuur_verslag(const char *json);       // brouwverslag (JSON-object) naar Niels ESP, herhaald tot de ack komt
void  net_modus(bool configuratie);              // schakelaar op Instellingen: configuratie (hotspot) of werking

void  instellingen_opslaan();                    // PID-waarden in flash (Preferences)
void  instellingen_laden();
