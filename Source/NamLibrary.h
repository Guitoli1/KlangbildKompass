#pragma once

// NAM-Bibliothek: listet einen Ordner samt Unterordnern sofort auf und misst jedes Profil einmal im Hintergrund.
// Die Messungen liegen in einer gemeinsamen Datei und gelten für alle Klangbild-Plugins und Instanzen.

#include <juce_data_structures/juce_data_structures.h>
#include <map>
#include <set>
#include "NamAnalysis.h"

namespace kompass
{
struct Entry
{
    juce::File file;
    juce::String name, folder, gear;                 // gear = Angaben aus der Datei (Hersteller, Modell, Art)
    bool measured = false, broken = false;
    Measurement m;
    juce::String kind() const { return juce::String (gainName (m.gain)) + (m.cab > 0.5f ? juce::String::fromUTF8 (" · mit Box") : juce::String()); }
};
using EntryPtr = std::shared_ptr<const Entry>;

//==============================================================================
// Gemerkte Messungen. Schlüssel: Pfad, Größe und Änderungszeit
class Cache
{
public:
    struct Item { Measurement m; juce::String gear; bool broken = false; };
    static Cache& get() { static Cache c; return c; }

    static juce::String key (const juce::File& f) { return f.getFullPathName() + "|" + juce::String (f.getSize()) + "|" + juce::String (f.getLastModificationTime().toMilliseconds()); }
    bool find (const juce::File& f, Item& out)
    {
        const juce::ScopedLock sl (lock);
        const auto it = items.find (key (f));
        if (it == items.end()) return false;
        out = it->second; return true;
    }
    void add (const juce::File& f, const Item& i) { const juce::ScopedLock sl (lock); items[key (f)] = i; dirty = true; }

    void save()
    {
        const juce::ScopedLock sl (lock);
        if (! dirty) return;
        juce::InterProcessLock ipl ("KlangbildKompassMessungen");
        const juce::InterProcessLock::ScopedLockType guard (ipl);
        auto mine = items;
        load();                                      // was andere Programme inzwischen gemessen haben, behalten
        for (auto& [k, v] : mine) items[k] = v;
        file().getParentDirectory().createDirectory();
        const juce::TemporaryFile tmp (file());
        {
            juce::FileOutputStream os (tmp.getFile());
            if (! os.openedOk()) return;
            os.writeInt (magic); os.writeInt ((int) sizeof (Measurement)); os.writeInt ((int) items.size());
            for (auto& [k, v] : items) { os.writeString (k); os.writeString (v.gear); os.writeBool (v.broken); os.write (&v.m, sizeof (Measurement)); }
            os.flush();
            if (os.getStatus().failed()) return;
        }
        if (tmp.overwriteTargetFileWithTemporary()) dirty = false;
    }

    static juce::File file() { return folder().getChildFile ("Kompass-Messungen.bin"); }
    static juce::File folder()
    {
       #if JUCE_MAC
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support/Klangbild");
       #else
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Klangbild");
       #endif
    }

private:
    static constexpr int magic = 0x4b4b0001;         // letzte Stellen: Fassung der Messung
    static_assert (std::is_trivially_copyable_v<Measurement>);
    Cache() { load(); }
    void load()
    {
        juce::FileInputStream is (file());
        if (! is.openedOk() || is.readInt() != magic || is.readInt() != (int) sizeof (Measurement)) return;
        const int n = is.readInt();
        for (int i = 0; i < n && ! is.isExhausted(); ++i)
        {
            const auto k = is.readString();
            Item it;
            it.gear = is.readString(); it.broken = is.readBool();
            if (is.read (&it.m, sizeof (Measurement)) != (int) sizeof (Measurement)) break;
            items[k] = it;
        }
    }
    juce::CriticalSection lock;
    std::map<juce::String, Item> items;
    bool dirty = false;
};

// Ein Profil messen – oder das gemerkte Ergebnis nehmen
inline Cache::Item measureFile (const juce::File& f, const std::function<bool()>& stop = {})
{
    Cache::Item it;
    if (Cache::get().find (f, it)) return it;
    it.broken = true;
    try
    {
        const auto json = nam::validate_nam_file (std::filesystem::path (f.getFullPathName().toStdString()));
        if (const auto md = json.find ("metadata"); md != json.end() && md->is_object())
        {
            juce::StringArray a;
            for (auto* k : { "gear_make", "gear_model", "tone_type" })
                if (const auto v = md->find (k); v != md->end() && v->is_string())
                    a.addIfNotAlreadyThere (juce::String (juce::CharPointer_UTF8 (v->template get<std::string>().c_str())).trim());
            a.removeEmptyStrings();
            it.gear = a.joinIntoString (" ").substring (0, 80);
        }
        nam::DspLoadOptions o; o.prewarm = false;
        auto dsp = nam::get_dsp (json, o);
        const double r = dsp != nullptr ? dsp->GetExpectedSampleRate() : 0.0;
        it.broken = dsp == nullptr || ! measure (*dsp, r > 0 ? r : 48000.0, it.m, stop);
    }
    catch (...) { it.broken = true; }
    if (it.broken) it.m = {};
    if (! (stop && stop())) Cache::get().add (f, it);
    return it;
}

//==============================================================================
class Library : private juce::Thread
{
public:
    static constexpr int maxFiles = 10000;
    Library() : juce::Thread ("Klangbild Kompass Bibliothek") {}
    ~Library() override { stopThread (10000); }

    static bool isNamFile (const juce::File& f) { return f.hasFileExtension ("nam"); }

    void scan (const juce::File& dir)
    {
        stopThread (10000);
        root = dir;
        { const juce::ScopedLock sl (lock); entries.clear(); }
        done = 0; total = 0; broken = 0;
        version++;
        if (dir.isDirectory()) startThread (juce::Thread::Priority::low);
    }

    juce::File getRoot() const { return root; }
    bool isScanning() const { return isThreadRunning(); }
    std::vector<EntryPtr> snapshot() const { const juce::ScopedLock sl (lock); return entries; }
    std::atomic<int> version { 0 }, done { 0 }, total { 0 }, broken { 0 };

    static juce::PropertiesFile& settings()
    {
        static juce::PropertiesFile file ([]
        {
            juce::PropertiesFile::Options o;
            o.applicationName = "KlangbildKompass";
            o.filenameSuffix = ".settings";
            o.folderName = "Klangbild";
            o.osxLibrarySubFolder = "Application Support";
            o.millisecondsBeforeSaving = 300;
            return o;
        }());
        return file;
    }
    static bool isFavourite (const juce::File& f) { return favourites().count (f.getFullPathName()) > 0; }
    static void toggleFavourite (const juce::File& f)
    {
        auto& s = favourites();
        if (! s.erase (f.getFullPathName())) s.insert (f.getFullPathName());
        juce::StringArray a;
        for (auto& p : s) a.add (p);
        settings().setValue ("favoriten", a.joinIntoString ("\n"));
        settings().saveIfNeeded();
    }

private:
    static std::set<juce::String>& favourites()
    {
        static std::set<juce::String> s = []
        {
            std::set<juce::String> r;
            for (auto& p : juce::StringArray::fromLines (settings().getValue ("favoriten")))
                if (p.isNotEmpty()) r.insert (p);
            return r;
        }();
        return s;
    }

    EntryPtr make (const juce::File& f, const Cache::Item* it) const
    {
        auto e = std::make_shared<Entry>();
        e->file = f;
        e->name = f.getFileNameWithoutExtension();
        const auto parent = f.getParentDirectory();
        e->folder = parent == root ? juce::String() : parent.getRelativePathFrom (root);
        if (it != nullptr) { e->measured = ! it->broken; e->broken = it->broken; e->m = it->m; e->gear = it->gear; }
        return e;
    }

    void run() override
    {
        std::vector<EntryPtr> list;
        for (const auto& it : juce::RangedDirectoryIterator (root, true, "*", juce::File::findFiles | juce::File::ignoreHiddenFiles))
        {
            if (threadShouldExit()) return;
            if (isNamFile (it.getFile()))
            {
                Cache::Item c;
                const bool known = Cache::get().find (it.getFile(), c);
                list.push_back (make (it.getFile(), known ? &c : nullptr));
                if (known) { ++done; if (c.broken) ++broken; }
            }
            if ((int) list.size() >= maxFiles) break;
        }
        total = (int) list.size();
        { const juce::ScopedLock sl (lock); entries = list; }
        version++;

        int fresh = 0;
        for (size_t i = 0; i < list.size(); ++i)
        {
            if (list[i]->measured || list[i]->broken) continue;
            const auto it = measureFile (list[i]->file, [this] { return threadShouldExit(); });
            if (threadShouldExit()) break;
            {
                const juce::ScopedLock sl (lock);
                entries[i] = make (list[i]->file, &it);
            }
            if (it.broken) ++broken;
            ++done; ++fresh;
            if (fresh % 5 == 0) version++;
            if (fresh % 40 == 0) Cache::get().save();
        }
        Cache::get().save();
        version++;
    }

    juce::File root;
    mutable juce::CriticalSection lock;
    std::vector<EntryPtr> entries;
};
} // namespace kompass
