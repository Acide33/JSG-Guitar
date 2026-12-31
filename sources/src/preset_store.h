// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
#pragma once
/*
    Presets de l'utilisateur en fichiers : un preset = un fichier .jsgpreset (le format XML de
    « Exporter ») dans Documents\JSG Guitar\Presets. Partagé par la version PC et le plug-in VST3 :
    les deux voient les mêmes presets, faciles à sauvegarder ou à copier sur un autre PC.

    Récupération : les presets enregistrés avant (dans le stockage interne de l'ancienne fenêtre
    Edge, dossier %LOCALAPPDATA%\JSG Guitar\Interface) sont relus une seule fois et rendus à
    l'interface, qui les enregistre en fichiers.
*/

#include <filesystem>
#include <string>
#include <vector>

namespace jsg
{

class PresetStore
{
public:
    /** folder : dossier des presets ; marker : fichier qui note que la récupération est faite ;
        oldProfiles : profils de navigateur où chercher d'anciens presets. */
    PresetStore (std::filesystem::path folder, std::filesystem::path marker, std::vector<std::filesystem::path> oldProfiles);

    /** Réponse à « presetList » : {"t":"presets","folder":…,"files":[{"name":…,"xml":…}],"recovered":[…]|null}. */
    std::string listMessage();

    bool save (const std::string& name, const std::string& xml, std::string& error);
    bool remove (const std::string& name);
    void markRecovered();

    const std::filesystem::path& getFolder() const { return folder; }

    /** Lit la valeur la plus récente de « jsg.userPresets » dans le stockage local d'un profil
        Chromium / Edge (base LevelDB). Vide si rien trouvé. Texte JSON en UTF-8. */
    static std::string readOldPresets (const std::filesystem::path& profile);

    /** Nom de fichier sûr pour un nom de preset. */
    static std::string fileNameFor (const std::string& name);

private:
    struct Entry { std::string name; std::filesystem::path file; std::string xml; };
    std::vector<Entry> scan();

    std::filesystem::path folder, marker;
    std::vector<std::filesystem::path> oldProfiles;
};

} // namespace jsg
