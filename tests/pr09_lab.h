// Packages with metadata entries, made up: sealed as the format seals them, whole or cut, and trophies to go with them.
// No file, identifier or key here comes from the game.
#pragma once

#include "bugreports04_lab.h"

#include "trophies/trophy_key.h"
#include "trophies/trophy_pack.h"
#include "trophies/trophy_service.h"
#include "trophies/trophy_store.h"

#include <bit>

namespace pr09 {

using namespace repair;

inline constexpr uint32_t kNpTitle = 0x0402, kNpBind = 0x0403, kSfo = 0x1000, kTrophyPack = 0x1400;
inline constexpr char kTitleFile[] = "sce_sys/nptitle.dat", kBindFile[] = "sce_sys/npbind.dat", kSfoFile[] = "sce_sys/param.sfo";
inline constexpr char kPackFile[] = "sce_sys/trophy/trophy00.trp";
inline constexpr size_t kTable = 0x1000, kTableEnd = 0x2000, kRow = 32, kOffsetField = 16, kSizeField = 20;
inline constexpr size_t kBindSize = 532, kSealedBindSize = 544;

// ---------------------------------------------------------------- entries ---

using EntryKey = std::array<uint8_t, 32>;
inline constexpr EntryKey kKeysNotLoaded{};
inline EntryKey PackageKey() { // the one PackageHead puts into a package
    EntryKey key;
    for (size_t i = 0; i < key.size(); ++i) {
        key[i] = uint8_t(0x10 + i);
    }
    return key;
}

struct Meta {
    uint32_t id;
    std::string contents;
    bool sealed = true;
};

inline size_t Field(size_t row, size_t field) { return kTable + row * kRow + field; }
inline uint32_t Be32At(const std::string& data, size_t at) {
    uint32_t value = 0;
    for (size_t i = 0; i < sizeof(value); ++i) {
        value = value << 8 | uint8_t(data[at + i]);
    }
    return value;
}

inline std::string Sealed(const std::string& row, std::string contents, const EntryKey& key) {
    contents.resize(Aligned(contents.size()));
    if (contents.empty()) {
        return contents;
    }
    uint8_t seed[64], iv_key[32];
    std::memcpy(seed, row.data(), 32);
    std::memcpy(seed + 32, key.data(), 32);
    crypto::AesKey aes;
    if (!crypto::Sha256(seed, sizeof(seed), iv_key) || !aes.Init(crypto::AesMode::kCbc, iv_key + 16) ||
        !aes.Encrypt(reinterpret_cast<uint8_t*>(contents.data()), contents.size(), iv_key)) {
        throw std::runtime_error("cannot seal an entry");
    }
    return contents;
}

// Adds entries to the table and their data to the end of the package, which then loses its last `cut` bytes.
inline std::string WithEntries(std::string package, const std::vector<Meta>& metas, const EntryKey& key = PackageKey(), size_t cut = 0) {
    uint32_t row = Be32At(package, 0x10);
    for (const Meta& meta : metas) {
        package.resize(Aligned(package.size()));
        std::string raw;
        for (const uint32_t word : {meta.id, 0u, meta.sealed ? 0x80000000u : 0u, 0u, uint32_t(package.size()), uint32_t(meta.contents.size()), 0u, 0u}) {
            AppendBe(raw, word);
        }
        if (Field(row, kRow) > kTableEnd) {
            throw std::logic_error("too many entries");
        }
        package.replace(Field(row++, 0), kRow, raw);
        package += meta.sealed ? Sealed(raw, meta.contents, key) : meta.contents;
    }
    package.resize(package.size() - cut);
    PutBe(package, 0x10, row);
    PutBe(package, 0x430, uint64_t(package.size()));
    return package;
}

inline std::string EmptyEnvelope() {
    std::string package(kTableEnd, '\0');
    PutBe(package, 0, uint32_t(0x7F434E54));
    PutBe(package, 0x18, uint32_t(kTable));
    return package;
}

// A package of metadata alone, for an extraction without LoadFiles: param.sfo in the first row, `metas` in the next ones.
inline std::string Envelope(std::vector<Meta> metas, size_t cut = 0) {
    metas.insert(metas.begin(), {kSfo, GameSfo(Usa()), false});
    return WithEntries(EmptyEnvelope(), metas, kKeysNotLoaded, cut);
}

struct Unsealed {
    PackageResult opened, result;
    Files files;
};
// `between` runs after the package was opened and before it is unpacked.
inline Unsealed Unseal(const std::string& package, const std::function<void(const fs::path& file)>& between = {}) {
    const TempFolder folder;
    const fs::path file = folder.path() / "metadata.pkg";
    Write(file, package);
    Unsealed done;
    Package source;
    done.result = done.opened = source.Open(Long(file));
    if (done.opened.ok()) {
        if (between) {
            between(file);
        }
        done.result = source.Extract(folder.path() / "out", {});
        done.files = ReadTree(folder.path() / "out");
    }
    return done;
}

// ---------------------------------------------------------------- npbind.dat ---

inline constexpr char kNpId[] = "NPWR00000_00", kOtherNpId[] = "NPWR00001_00";

inline std::string Sha1Of(std::string_view text) {
    uint8_t digest[20];
    if (!crypto::Sha1(reinterpret_cast<const uint8_t*>(text.data()), text.size(), digest)) {
        throw std::runtime_error("SHA-1 failed");
    }
    return {reinterpret_cast<const char*>(digest), sizeof(digest)};
}

inline std::string NpBind(uint32_t seed = 1, const std::string& id = kNpId) {
    std::string bind("\xD2\x94\xA0\x18", 4);
    bind.resize(0x80);
    bind += std::string("\x00\x10\x00\x0C", 4) + id;
    bind += Noise(512 - bind.size(), seed);
    return bind + Sha1Of(bind);
}
inline bool FooterIsRight(const std::string& bind) {
    return bind.size() == kBindSize && Sha1Of(std::string_view(bind).substr(0, 512)) == bind.substr(512);
}
// What launcher 0.1.0 installed: the bytes after the last whole block are not the contents.
inline std::string BindOf010(std::string bind) {
    for (size_t i = bind.size() / 16 * 16; i < bind.size(); ++i) {
        bind[i] = static_cast<char>(bind[i] ^ 0x5A);
    }
    return bind;
}

// ---------------------------------------------------------------- trophies ---

inline trophies::TrophyKey MadeUpTrophyKey() {
    trophies::TrophyKey key;
    for (size_t i = 0; i < key.size(); ++i) {
        key[i] = uint8_t(0x21 + i);
    }
    return key;
}

inline std::string TrophyList(const std::string& id, std::string xml) {
    const trophies::TrophyKey trophy_key = MadeUpTrophyKey();
    uint8_t list_key[16] = {}, no_iv[16] = {}, iv[16];
    std::memcpy(list_key, id.data(), std::min(id.size(), sizeof(list_key)));
    std::fill(std::begin(iv), std::end(iv), uint8_t(7));
    std::string out(reinterpret_cast<const char*>(iv), sizeof(iv));
    xml.resize(Aligned(xml.size()));
    crypto::AesKey first, second;
    if (!first.Init(crypto::AesMode::kCbc, trophy_key.data()) || !first.Encrypt(list_key, sizeof(list_key), no_iv) ||
        !second.Init(crypto::AesMode::kCbc, list_key) || !second.Encrypt(reinterpret_cast<uint8_t*>(xml.data()), xml.size(), iv)) {
        throw std::runtime_error("cannot seal a trophy list");
    }
    return out + xml;
}

// Trophy 0 is the Platinum of 1 and 2. `icon` is every trophy's picture.
inline std::string TrophyPack(const std::string& icon = "a made-up icon", const std::string& id = kNpId) {
    const std::string conf = "<trophyconf><npcommid>" + id + "</npcommid><trophy id=\"0\" hidden=\"no\" ttype=\"P\" pid=\"-1\"/>"
                             "<trophy id=\"1\" hidden=\"no\" ttype=\"G\" pid=\"0\"/><trophy id=\"2\" hidden=\"yes\" ttype=\"B\" pid=\"0\"/></trophyconf>";
    std::string texts = "<trophyconf><title-name>Made-up trophies</title-name><title-detail>For tests</title-detail>";
    for (const char* number : {"0", "1", "2"}) {
        texts += std::string("<trophy id=\"") + number + "\"><name>Trophy " + number + "</name><detail>Do it</detail></trophy>";
    }
    const std::vector<std::tuple<std::string, uint32_t, std::string>> entries{
        {"TROPCONF.ESFM", 3, TrophyList(id, conf)}, {"TROP.ESFM", 3, TrophyList(id, texts + "</trophyconf>")},
        {"TROP000.PNG", 0, icon + "0"}, {"TROP001.PNG", 0, icon + "1"}, {"TROP002.PNG", 0, icon + "2"}};
    std::string pack, data;
    AppendBe(pack, uint32_t(0xDCA24D00));
    pack.resize(0x10);
    AppendBe(pack, uint32_t(entries.size()));
    AppendBe(pack, uint32_t(64));
    pack.resize(0x60);
    const size_t data_at = pack.size() + entries.size() * 64;
    for (const auto& [name, flag, contents] : entries) {
        std::string row = name;
        row.resize(32);
        AppendBe(row, uint64_t(data_at + data.size()));
        AppendBe(row, uint64_t(contents.size()));
        AppendBe(row, flag);
        row.resize(64);
        pack += row;
        data += contents;
    }
    return pack + data;
}

inline fs::path UserOf(const Port& port) { return port.folder() / "user"; }
inline void GiveTrophyKey(const fs::path& user) { REQUIRE(trophies::StoreTrophyKey(user, MadeUpTrophyKey(), trophies::KeySource::kEntered)); }

// The trophies the user has, with their dates.
inline std::map<int, int64_t> Unlocks(const fs::path& user, const std::string& id = kNpId) {
    trophies::TrophyStore store(trophies::TrophyDirectory(user, id), id, 1);
    store.Load();
    return store.Unlocked();
}

// The trophy calls of a game that runs from `app0`, at a clock that stands still.
class Session {
public:
    Session(const fs::path& app0, const fs::path& user, int64_t now) {
        service.SetClock([now] { return now; });
        service.Configure(app0, user);
        REQUIRE(service.CreateContext(&context_, 1, 0, 0) == 0 && service.CreateHandle(&handle_) == 0);
        REQUIRE(service.RegisterContext(context_, handle_, 0) == 0);
    }
    int32_t Unlock(int id) { return service.UnlockTrophy(context_, handle_, id, &platinum); }
    uint32_t Unlocked() {
        trophies::FlagArray flags;
        uint32_t total = 0, unlocked = 0;
        REQUIRE(service.GetUnlockState(context_, handle_, &flags, &total) == 0);
        for (const auto word : flags.bits) {
            unlocked += std::popcount(word);
        }
        return unlocked;
    }

    trophies::TrophyService service;
    int32_t platinum = trophies::kNoTrophy;

private:
    int32_t context_ = 0, handle_ = 0;
};

// ---------------------------------------------------------------- games ---

inline const char* EntryFile(uint32_t id) {
    switch (id) {
    case kNpTitle: return kTitleFile;
    case kNpBind: return kBindFile;
    case kTrophyPack: return kPackFile;
    }
    throw std::logic_error("no name for this entry");
}

struct Game {
    Files files;             // of the inner file system, and param.sfo
    std::vector<Meta> metas; // of the entry table

    // What an installation of it has; a file of the inner file system goes before the entry with its name.
    Files Installed() const {
        Files entries;
        for (const Meta& meta : metas) {
            entries[EntryFile(meta.id)] = meta.contents;
        }
        return Overlay(entries, files);
    }
};

inline uint32_t SeedOf(const GameBuild& build) {
    uint32_t seed = 2166136261u;
    for (const char c : BuildKey(build)) {
        seed = (seed ^ uint8_t(c)) * 16777619u;
    }
    return seed;
}
inline std::string BindOf(const GameBuild& build) { return NpBind(SeedOf(build)); }

// The entries as in the real packages: nptitle.dat of 160 bytes and npbind.dat of 532 are sealed, the trophies are not.
inline Game WithMetadata(const GameBuild& build, Files files) {
    files.erase(kPackFile);
    return {std::move(files), {{kNpTitle, Noise(160, SeedOf(build) + 1)}, {kNpBind, BindOf(build)}, {kTrophyPack, TrophyPack(), false}}};
}
inline Game BaseGame(const GameBuild& build) { return WithMetadata(build, LabGame(build)); }

// npbind.dat is the last entry then, so a cut package loses its end.
inline Game WithoutTrophies(Game game) {
    std::erase_if(game.metas, [](const Meta& meta) { return meta.id == kTrophyPack; });
    return game;
}
// Not every real update brings trophies.
inline Game UpdateGame(const GameBuild& build) { return WithoutTrophies(WithMetadata(build, LabUpdate(build))); }

inline fs::path PutGame(const Port& port, const std::string& name, const Game& game, size_t cut = 0) {
    const fs::path file = port.temp() / "player" / (name + ".pkg");
    Write(file, WithEntries(FakePackage(game.files), game.metas, PackageKey(), cut));
    return file;
}

inline Files From010(Files installed) {
    installed[kBindFile] = BindOf010(installed.at(kBindFile));
    return installed;
}

inline std::string InstalledBind(const Port& port, const GameBuild& build) { return Read(port.Paths(build).app0 / kBindFile); }

} // namespace pr09
