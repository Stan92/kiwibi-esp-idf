// ============================================================================
// Watcher.h — Pourquoi la carte ne joint pas Kiwibi (usage interne au composant)
// ============================================================================
#pragma once

#include <optional>

#include "kiwibi/Protocol.h"

namespace kiwibi::watcher {

    // Une erreur de plus, gardée en mémoire permanente (voir WorthSaving).
    void Note(ConnectionError error);

    // Faux tant que la carte n'a pas d'adresse IP : une erreur du serveur ne dirait alors rien de
    // plus que celle du Wi-Fi, déjà notée. Vrai si le Wi-Fi n'est pas écouté.
    bool NetworkUp();

    // À la liaison réussie : la dernière erreur, une seule fois, puis plus rien.
    std::optional<LastError> Take();

} // namespace kiwibi::watcher
