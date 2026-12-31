// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
#include "preset_store.h"
#include "json.h"
#include "paths.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>

namespace jsg
{

namespace
{
    std::string readFile (const std::filesystem::path& p)
    {
        std::ifstream f (p, std::ios::binary);
        return std::string ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
    }

    std::string unescapeXml (std::string s)
    {
        const std::pair<const char*, const char*> table[] = { { "&quot;", "\"" }, { "&apos;", "'" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&amp;", "&" } };
        for (const auto& [from, to] : table)
            for (size_t i = 0; (i = s.find (from, i)) != std::string::npos; i += std::strlen (to))
                s.replace (i, std::strlen (from), to);
        return s;
    }

    /** Nom du preset écrit dans le fichier (attribut name de <JSGPRESET>), sinon le nom du fichier. */
    std::string presetNameIn (const std::string& xml, const std::string& fallback)
    {
        const size_t root = xml.find ("<JSGPRESET");
        if (root == std::string::npos) return {};
        const size_t end = xml.find ('>', root);
        const size_t attr = xml.find ("name=\"", root);
        if (attr == std::string::npos || attr > end) return fallback;
        const size_t close = xml.find ('"', attr + 6);
        if (close == std::string::npos || close > end) return fallback;
        const std::string name = unescapeXml (xml.substr (attr + 6, close - attr - 6));
        return name.empty() ? fallback : name;
    }

    //==========================================================================
    // Lecture minimale d'une base LevelDB (stockage local de Chromium / Edge), en lecture seule

    bool readVarint (const uint8_t*& p, const uint8_t* end, uint64_t& v)
    {
        v = 0;
        for (int shift = 0; shift <= 63 && p < end; shift += 7)
        {
            const uint8_t b = *p++;
            v |= (uint64_t) (b & 0x7f) << shift;
            if ((b & 0x80) == 0) return true;
        }
        return false;
    }

    /** Décompression Snappy (format des blocs de LevelDB). */
    bool snappyDecompress (const uint8_t* p, size_t size, std::string& out)
    {
        const uint8_t* end = p + size;
        uint64_t length = 0;
        if (! readVarint (p, end, length) || length > (64u << 20)) return false;
        out.clear();
        out.reserve ((size_t) length);
        while (p < end)
        {
            const uint8_t tag = *p++;
            if ((tag & 3) == 0)   // texte tel quel
            {
                size_t len = (size_t) (tag >> 2);
                if (len >= 60)
                {
                    const int bytes = (int) len - 59;
                    if (end - p < bytes) return false;
                    len = 0;
                    for (int i = 0; i < bytes; ++i) len |= (size_t) p[i] << (8 * i);
                    p += bytes;
                }
                ++len;
                if ((size_t) (end - p) < len) return false;
                out.append ((const char*) p, len);
                p += len;
            }
            else   // copie d'un passage déjà écrit
            {
                size_t len = 0, offset = 0;
                if ((tag & 3) == 1)
                {
                    if (p >= end) return false;
                    len = 4 + ((tag >> 2) & 7);
                    offset = ((size_t) (tag >> 5) << 8) | *p++;
                }
                else if ((tag & 3) == 2)
                {
                    if (end - p < 2) return false;
                    len = 1 + (tag >> 2);
                    offset = (size_t) p[0] | ((size_t) p[1] << 8);
                    p += 2;
                }
                else
                {
                    if (end - p < 4) return false;
                    len = 1 + (tag >> 2);
                    offset = (size_t) p[0] | ((size_t) p[1] << 8) | ((size_t) p[2] << 16) | ((size_t) p[3] << 24);
                    p += 4;
                }
                if (offset == 0 || offset > out.size()) return false;
                const size_t from = out.size() - offset;
                for (size_t i = 0; i < len; ++i) out.push_back (out[from + i]);
            }
        }
        return out.size() == length;
    }

    /** Valeur trouvée pour la clé cherchée, avec son numéro de séquence (la plus récente gagne). */
    struct Found { uint64_t sequence = 0; bool deleted = false; std::string value; bool any = false; };

    /** La clé du stockage local est-elle « jsg.userPresets » d'une page de JSG Guitar (127.0.0.1:478xx) ? */
    bool isPresetKey (const std::string& key)
    {
        static const std::string name = "jsg.userPresets";
        if (key.size() < name.size() + 1 || key.compare (key.size() - name.size(), name.size(), name) != 0) return false;
        return key.find ("127.0.0.1:478") != std::string::npos || key.find ("localhost:478") != std::string::npos;
    }

    void consider (Found& f, const std::string& userKey, uint64_t sequence, bool deleted, const std::string& value)
    {
        if (! isPresetKey (userKey) || (f.any && sequence < f.sequence)) return;
        f.any = true;
        f.sequence = sequence;
        f.deleted = deleted;
        f.value = deleted ? std::string() : value;
    }

    /** Journal (.log) : enregistrements de 32 Ko regroupés en lots d'écritures. */
    void scanLog (const std::string& data, Found& found)
    {
        std::string batch;
        const size_t blockSize = 32768;
        size_t pos = 0;
        const auto handleBatch = [&] (const std::string& b)
        {
            if (b.size() < 12) return;
            const uint8_t* p = (const uint8_t*) b.data();
            const uint8_t* end = p + b.size();
            uint64_t sequence = 0;
            std::memcpy (&sequence, p, 8);
            uint32_t count = 0;
            std::memcpy (&count, p + 8, 4);
            p += 12;
            for (uint32_t i = 0; i < count && p < end; ++i)
            {
                const uint8_t type = *p++;
                uint64_t klen = 0;
                if (! readVarint (p, end, klen) || (uint64_t) (end - p) < klen) return;
                const std::string key ((const char*) p, (size_t) klen);
                p += klen;
                std::string value;
                if (type == 1)
                {
                    uint64_t vlen = 0;
                    if (! readVarint (p, end, vlen) || (uint64_t) (end - p) < vlen) return;
                    value.assign ((const char*) p, (size_t) vlen);
                    p += vlen;
                }
                consider (found, key, sequence + i, type == 0, value);
            }
        };

        while (pos + 7 <= data.size())
        {
            const size_t leftInBlock = blockSize - pos % blockSize;
            if (leftInBlock < 7) { pos += leftInBlock; continue; }
            const uint8_t* h = (const uint8_t*) data.data() + pos;
            const size_t length = (size_t) h[4] | ((size_t) h[5] << 8);
            const uint8_t type = h[6];
            if (type == 0 && length == 0) { pos += leftInBlock; continue; }   // remplissage
            if (pos + 7 + length > data.size()) break;
            const std::string fragment (data, pos + 7, length);
            pos += 7 + length;
            if (type == 1)      { handleBatch (fragment); batch.clear(); }
            else if (type == 2) batch = fragment;
            else if (type == 3) batch += fragment;
            else if (type == 4) { batch += fragment; handleBatch (batch); batch.clear(); }
        }
    }

    /** Lit un bloc d'une table (.ldb), décompressé si besoin. */
    bool readBlock (const std::string& file, uint64_t offset, uint64_t size, std::string& out)
    {
        if (offset + size + 5 > file.size()) return false;
        const uint8_t type = (uint8_t) file[(size_t) (offset + size)];
        if (type == 0) { out.assign (file, (size_t) offset, (size_t) size); return true; }
        if (type == 1) return snappyDecompress ((const uint8_t*) file.data() + offset, (size_t) size, out);
        return false;   // autre compression : non lue
    }

    /** Entrées d'un bloc (clés partagées par préfixe). */
    template <class Fn>
    void forEachEntry (const std::string& block, Fn&& fn)
    {
        if (block.size() < 4) return;
        uint32_t restarts = 0;
        std::memcpy (&restarts, block.data() + block.size() - 4, 4);
        if ((size_t) restarts * 4 + 4 > block.size()) return;
        const uint8_t* p = (const uint8_t*) block.data();
        const uint8_t* end = p + block.size() - 4 - (size_t) restarts * 4;
        std::string key;
        while (p < end)
        {
            uint64_t shared = 0, nonShared = 0, valueLength = 0;
            if (! readVarint (p, end, shared) || ! readVarint (p, end, nonShared) || ! readVarint (p, end, valueLength)) return;
            if (shared > key.size() || (uint64_t) (end - p) < nonShared + valueLength) return;
            key.resize ((size_t) shared);
            key.append ((const char*) p, (size_t) nonShared);
            p += nonShared;
            const std::string value ((const char*) p, (size_t) valueLength);
            p += valueLength;
            fn (key, value);
        }
    }

    void scanTable (const std::string& file, Found& found)
    {
        if (file.size() < 48) return;
        const uint8_t* footer = (const uint8_t*) file.data() + file.size() - 48;
        const uint8_t* end = footer + 40;
        uint64_t metaOffset = 0, metaSize = 0, indexOffset = 0, indexSize = 0;
        if (! readVarint (footer, end, metaOffset) || ! readVarint (footer, end, metaSize)
            || ! readVarint (footer, end, indexOffset) || ! readVarint (footer, end, indexSize)) return;
        std::string index;
        if (! readBlock (file, indexOffset, indexSize, index)) return;

        forEachEntry (index, [&] (const std::string&, const std::string& handle)
        {
            const uint8_t* h = (const uint8_t*) handle.data();
            uint64_t offset = 0, size = 0;
            if (! readVarint (h, h + handle.size(), offset) || ! readVarint (h, h + handle.size(), size)) return;
            std::string block;
            if (! readBlock (file, offset, size, block)) return;
            forEachEntry (block, [&] (const std::string& internalKey, const std::string& value)
            {
                if (internalKey.size() < 8) return;
                uint64_t tag = 0;
                std::memcpy (&tag, internalKey.data() + internalKey.size() - 8, 8);
                consider (found, internalKey.substr (0, internalKey.size() - 8), tag >> 8, (tag & 0xff) == 0, value);
            });
        });
    }

    /** Valeur du stockage local de Chromium -> UTF-8 (préfixe 1 : Latin-1, préfixe 0 : UTF-16LE). */
    std::string decodeStorageValue (const std::string& v)
    {
        if (v.empty()) return {};
        std::string out;
        const auto put = [&out] (uint32_t c)
        {
            if (c < 0x80) out += (char) c;
            else if (c < 0x800) { out += (char) (0xC0 | (c >> 6)); out += (char) (0x80 | (c & 0x3F)); }
            else if (c < 0x10000) { out += (char) (0xE0 | (c >> 12)); out += (char) (0x80 | ((c >> 6) & 0x3F)); out += (char) (0x80 | (c & 0x3F)); }
            else { out += (char) (0xF0 | (c >> 18)); out += (char) (0x80 | ((c >> 12) & 0x3F)); out += (char) (0x80 | ((c >> 6) & 0x3F)); out += (char) (0x80 | (c & 0x3F)); }
        };
        if (v[0] == 1)
            for (size_t i = 1; i < v.size(); ++i) put ((uint8_t) v[i]);
        else if (v[0] == 0)
            for (size_t i = 1; i + 1 < v.size(); i += 2)
            {
                uint32_t c = (uint8_t) v[i] | ((uint32_t) (uint8_t) v[i + 1] << 8);
                if (c >= 0xD800 && c < 0xDC00 && i + 3 < v.size())
                {
                    const uint32_t lo = (uint8_t) v[i + 2] | ((uint32_t) (uint8_t) v[i + 3] << 8);
                    if (lo >= 0xDC00 && lo < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); i += 2; }
                }
                put (c);
            }
        else return v;
        return out;
    }
}

//==============================================================================
PresetStore::PresetStore (std::filesystem::path f, std::filesystem::path m, std::vector<std::filesystem::path> old)
    : folder (std::move (f)), marker (std::move (m)), oldProfiles (std::move (old))
{
}

std::string PresetStore::fileNameFor (const std::string& name)
{
    std::string s;
    for (unsigned char c : name)
        s += (c < 32 || std::strchr ("\\/:*?\"<>|", c) != nullptr) ? '-' : (char) c;
    while (! s.empty() && (s.back() == '.' || s.back() == ' ')) s.pop_back();   // interdit par Windows
    if (s.empty()) s = "Preset";
    return s + ".jsgpreset";
}

std::vector<PresetStore::Entry> PresetStore::scan()
{
    std::vector<Entry> list;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator (folder, ec))
    {
        if (! e.is_regular_file (ec)) continue;
        auto ext = toUtf8 (e.path().extension());
        std::transform (ext.begin(), ext.end(), ext.begin(), [] (unsigned char c) { return (char) std::tolower (c); });
        if (ext != ".jsgpreset" && ext != ".xml") continue;
        std::string xml = readFile (e.path());
        if (xml.size() > 1000000) continue;
        const std::string name = presetNameIn (xml, toUtf8 (e.path().stem()));
        if (name.empty()) continue;   // pas un preset JSG Guitar
        list.push_back ({ name, e.path(), std::move (xml) });
    }
    std::sort (list.begin(), list.end(), [] (const Entry& a, const Entry& b) { return a.name < b.name; });
    return list;
}

std::string PresetStore::listMessage()
{
    std::error_code ec;
    std::filesystem::create_directories (folder, ec);

    std::ostringstream o;
    o << "{\"t\":\"presets\",\"folder\":" << json::quote (toUtf8 (folder)) << ",\"files\":[";
    bool first = true;
    for (const auto& e : scan())
    {
        o << (first ? "" : ",") << "{\"name\":" << json::quote (e.name) << ",\"xml\":" << json::quote (e.xml) << "}";
        first = false;
    }
    o << "],\"recovered\":";

    // Anciens presets (une seule fois) : le texte JSON tel que l'ancienne fenêtre l'avait gardé
    std::string recovered;
    if (! std::filesystem::exists (marker, ec))
        for (const auto& profile : oldProfiles)
        {
            const std::string found = readOldPresets (profile);
            json::Value v;
            if (! found.empty() && json::parse (found, v) && ! v.items.empty()) { recovered = found; break; }
        }
    o << (recovered.empty() ? std::string ("null") : recovered) << "}";
    return o.str();
}

bool PresetStore::save (const std::string& name, const std::string& xml, std::string& error)
{
    if (name.empty() || xml.find ("<JSGPRESET") == std::string::npos) { error = "preset invalide"; return false; }
    std::error_code ec;
    std::filesystem::create_directories (folder, ec);

    // Même nom qu'un preset existant : on remplace son fichier
    std::filesystem::path target = folder / fromUtf8 (fileNameFor (name));
    for (const auto& e : scan()) if (e.name == name) { target = e.file; break; }

    std::filesystem::path temp = target;
    temp += ".tmp";
    {
        std::ofstream f (temp, std::ios::binary | std::ios::trunc);
        if (! f) { error = "impossible d'écrire dans " + toUtf8 (folder); return false; }
        f.write (xml.data(), (std::streamsize) xml.size());
        if (! f) { error = "écriture interrompue"; return false; }
    }
    std::filesystem::rename (temp, target, ec);
    if (ec) { std::filesystem::remove (temp, ec); error = "impossible de remplacer le fichier"; return false; }
    return true;
}

bool PresetStore::remove (const std::string& name)
{
    bool removed = false;
    std::error_code ec;
    for (const auto& e : scan())
        if (e.name == name) removed = std::filesystem::remove (e.file, ec) || removed;
    return removed;
}

void PresetStore::markRecovered()
{
    std::error_code ec;
    std::filesystem::create_directories (marker.parent_path(), ec);
    std::ofstream (marker) << "Anciens presets récupérés dans " << toUtf8 (folder) << "\n";
}

std::string PresetStore::readOldPresets (const std::filesystem::path& profile)
{
    const auto db = profile / "Default" / "Local Storage" / "leveldb";
    std::error_code ec;
    if (! std::filesystem::is_directory (db, ec)) return {};

    // Les tables d'abord, puis le journal : la séquence décide de la valeur la plus récente
    Found found;
    std::vector<std::filesystem::path> logs;
    for (const auto& e : std::filesystem::directory_iterator (db, ec))
    {
        const auto ext = e.path().extension().string();
        if (ext == ".ldb" || ext == ".sst") scanTable (readFile (e.path()), found);
        else if (ext == ".log") logs.push_back (e.path());
    }
    for (const auto& log : logs) scanLog (readFile (log), found);
    if (! found.any || found.deleted) return {};
    return decodeStorageValue (found.value);
}

} // namespace jsg
