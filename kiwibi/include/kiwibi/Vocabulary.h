// ============================================================================
// Vocabulary.h — Les codes que Kiwibi connaît d'avance
// ============================================================================
// Écrire kiwibi::Measure::Temperature plutôt que « temperature » : une faute de
// frappe ne compile pas, et l'éditeur propose la liste.
//
//   - Category : le rôle principal de la carte, pour son icône dans Kiwibi
//     (Client::SetCategory). Une carte qui fait plusieurs choses en garde une seule :
//     ses fonctions, elles, viennent de ses mesures, événements et ordres.
//   - Measure, Event : le vocabulaire commun. Kiwibi en connaît déjà le nom, l'unité
//     et les décimales : rien à décrire (DescribeMeasure est inutile pour eux).
//
// Ce ne sont que des textes : un code ajouté à Kiwibi après cette version du
// composant s'emploie en toutes lettres, sans attendre la suivante.
// ============================================================================
#pragma once

#include <string>

namespace kiwibi {

    namespace Category {
        inline constexpr const char* Sensor = "sensor";       // capteur : température, humidité, air…
        inline constexpr const char* Motion = "motion";       // détecteur de présence
        inline constexpr const char* Contact = "contact";     // ouverture d'une porte, d'une fenêtre
        inline constexpr const char* Camera = "camera";
        inline constexpr const char* Light = "light";         // lampe, ampoule
        inline constexpr const char* Plug = "plug";           // prise commandée
        inline constexpr const char* Switch = "switch";       // interrupteur, relais
        inline constexpr const char* Climate = "climate";     // chauffage, climatisation, ventilation
        inline constexpr const char* Meter = "meter";         // compteur d'électricité, d'eau
        inline constexpr const char* Display = "display";     // écran
        inline constexpr const char* Watch = "watch";         // montre, horloge
        inline constexpr const char* Radio = "radio";
        inline constexpr const char* Speaker = "speaker";     // enceinte, sonnette
        inline constexpr const char* Gateway = "gateway";     // passerelle vers d'autres objets
        inline constexpr const char* Other = "other";
    }

    namespace Measure {
        inline constexpr const char* Temperature = "temperature";          // °C
        inline constexpr const char* Humidity = "humidity";                // %
        inline constexpr const char* Pressure = "pressure";                // hPa
        inline constexpr const char* Light = "light";                      // lux
        inline constexpr const char* Sound = "sound";                      // dB
        inline constexpr const char* GasLevel = "gas_level";               // %, valeur brute
        inline constexpr const char* GasResistance = "gas_resistance";     // Ω
        inline constexpr const char* ChipTemperature = "chip_temperature"; // °C
        inline constexpr const char* StorageFree = "storage_free";         // % de la carte mémoire
        inline constexpr const char* Battery = "battery";                  // %, de 0 à 100
        inline constexpr const char* BatteryVoltage = "battery_voltage";   // V
    }

    namespace Event {
        inline constexpr const char* Motion = "motion";
        inline constexpr const char* Person = "person";
        inline constexpr const char* Snapshot = "snapshot";
        inline constexpr const char* Moved = "moved";
        inline constexpr const char* WindowOpen = "window_open";
        inline constexpr const char* AirPoor = "air_poor";
        inline constexpr const char* GasAlarm = "gas_alarm";
        // Envoyé seul par le composant, une fois par démarrage : donnée « reason » (voir Reason).
        inline constexpr const char* Restarted = "restarted";
    }

    // Les raisons d'un redémarrage, dans la donnée « reason » de l'événement « restarted ».
    namespace Reason {
        inline constexpr const char* PowerOn = "power_on";       // mise sous tension
        inline constexpr const char* Software = "software";      // redémarrage voulu par le programme
        inline constexpr const char* Crash = "crash";            // plantage
        inline constexpr const char* Watchdog = "watchdog";      // programme bloqué, relancé par le chien de garde
        inline constexpr const char* Brownout = "brownout";      // tension trop basse
        inline constexpr const char* Sleep = "sleep";            // réveil d'un sommeil profond
        inline constexpr const char* Button = "button";          // bouton de remise à zéro
        inline constexpr const char* Unknown = "unknown";
    }

    // Vrai si Kiwibi connaît cette catégorie (dans cette version du composant).
    bool IsKnownCategory(const std::string& category);

} // namespace kiwibi
