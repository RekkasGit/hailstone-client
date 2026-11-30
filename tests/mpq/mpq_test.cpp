// MPQ archives (assets/mpq/mpq.h, assets/mpq/mpq_crypt.h, docs/formats/mpq.md): the hash and cipher against the
// format's published keys, every way a file may be stored, the header variants, and what is refused, by name.
// The archives are made by tests/mpq/mpq_writer.h; no archive of a game is needed or committed.

#include <doctest/doctest.h>

#include <algorithm>
#include <functional>
#include <random>
#include <string>

#include "assets/mpq/mpq.h"
#include "assets/mpq/mpq_crypt.h"
#include "mpq/mpq_writer.h"

using namespace hailstone;
using namespace hailstone::assets;
using namespace hailstone::test;

namespace {

// Text that compresses (repeated words) and bytes that do not (a fixed random run), each a few sectors long.
std::vector<std::byte> compressible(std::size_t n) {
    std::string s;
    while (s.size() < n) s += "the quick brown fox jumps over the lazy dog " + std::to_string(s.size() % 97) + "\n";
    s.resize(n);
    return mpq_bytes(s);
}

std::vector<std::byte> incompressible(std::size_t n, unsigned seed) {
    std::mt19937 rng(seed);
    std::vector<std::byte> out(n);
    for (auto& b : out) b = static_cast<std::byte>(rng() & 0xff);
    return out;
}

std::string error_of(const std::function<void()>& f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

bool contains(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

} // namespace

TEST_CASE("MPQ crypt: the hash gives the format's published table keys; names in any case, either slash") {
    // The keys every MPQ reader uses for the two tables ("(hash table)", "(block table)").
    CHECK(mpq_hash("(hash table)", MpqHash::FileKey) == 0xC3AF3770u);
    CHECK(mpq_hash("(block table)", MpqHash::FileKey) == 0xEC83B3A3u);
    CHECK(mpq_hash("models/tree.m2", MpqHash::NameA) == mpq_hash("MODELS\\TREE.M2", MpqHash::NameA));
    CHECK(mpq_hash("tree.m2", MpqHash::NameA) != mpq_hash("tree.m2", MpqHash::NameB));
    // A file's key takes its name without folders; the adjusted key its offset and size too.
    CHECK(mpq_file_key("a\\b\\tree.m2", 0, 0, false) == mpq_hash("tree.m2", MpqHash::FileKey));
    CHECK(mpq_file_key("tree.m2", 100, 7, true) == ((mpq_hash("tree.m2", MpqHash::FileKey) + 100) ^ 7u));

    auto data = incompressible(23, 1);
    const auto original = data;
    mpq_encrypt(data, 0x12345678);
    CHECK(data != original);
    CHECK(std::equal(data.begin() + 20, data.end(), original.begin() + 20)); // the 3 bytes past the last word
    mpq_decrypt(data, 0x12345678);
    CHECK(data == original);
}

TEST_CASE("MPQ: every way of storing a file reads back") {
    std::vector<MpqTestFile> files;
    int n = 0;
    for (bool single : {false, true})
        for (MpqPack pack : {MpqPack::None, MpqPack::Zlib, MpqPack::Bzip2})
            for (int crypt = 0; crypt < 3; ++crypt)
                for (bool crc : {false, true})
                    for (bool squeezable : {true, false}) {
                        if (crc && (single || pack == MpqPack::None)) continue; // checksums go with compressed sectors
                        MpqTestFile f;
                        f.name = "Data\\file" + std::to_string(n++) + ".bin";
                        f.data = squeezable ? compressible(2000 + static_cast<std::size_t>(n))
                                            : incompressible(1500 + static_cast<std::size_t>(n), static_cast<unsigned>(n));
                        f.pack = pack;
                        f.single_unit = single;
                        f.encrypted = crypt > 0;
                        f.fix_key = crypt == 2;
                        f.sector_crc = crc;
                        files.push_back(f);
                    }
    MpqTestOptions o;
    o.hash_size = 128;
    const MpqArchive a = MpqArchive::from_memory(make_mpq(files, o));
    CHECK(a.sector_size() == 512);
    for (const auto& f : files) {
        CAPTURE(f.name);
        const auto data = a.read(f.name);
        REQUIRE(data);
        CHECK(*data == f.data);
    }
}

TEST_CASE("MPQ: names, entries, delete markers, the listfile and empty files") {
    MpqTestFile tree{"World\\Models\\Tree.m2", compressible(700), MpqPack::Zlib};
    MpqTestFile empty{"empty.txt", {}};
    MpqTestFile gone{"World\\Old.m2"};
    gone.delete_marker = true;
    const MpqArchive a = MpqArchive::from_memory(make_mpq({tree, empty, gone}));
    CHECK(a.entry("world/models/tree.M2") == MpqArchive::Entry::Present);
    CHECK(a.entry("World\\Old.m2") == MpqArchive::Entry::Deleted);
    CHECK(a.entry("World\\New.m2") == MpqArchive::Entry::Missing);
    CHECK(a.read("WORLD/MODELS/TREE.M2") == tree.data);
    CHECK_FALSE(a.read("World\\Old.m2"));
    CHECK_FALSE(a.read("nothing"));
    const auto e = a.read("empty.txt");
    REQUIRE(e);
    CHECK(e->empty());
    const auto names = a.listfile();
    // The listfile does not list itself (tests/mpq/mpq_writer.h, as many archives' do not).
    REQUIRE(names.size() == 3);
    CHECK(names[0] == "World\\Models\\Tree.m2");
    CHECK(names[2] == "World\\Old.m2");
}

TEST_CASE("MPQ: locales, deleted hash slots and larger sectors") {
    MpqTestFile german{"text.txt", mpq_bytes("deutsch")};
    german.locale = 0x407;
    MpqTestFile neutral{"text.txt", mpq_bytes("neutral")};
    MpqTestFile only_french{"only.txt", mpq_bytes("francais")};
    only_french.locale = 0x40c;
    MpqTestOptions o;
    o.tombstones = true; // every name's probe passes a deleted slot first
    o.sector_shift = 3;  // 4 KiB, as the 3.3.5-era client's archives
    MpqTestFile big{"big.bin", compressible(20000), MpqPack::Zlib};
    const MpqArchive a = MpqArchive::from_memory(make_mpq({german, neutral, only_french, big}, o));
    CHECK(a.sector_size() == 4096);
    // The neutral entry over another locale's; a locale's alone when there is no neutral one.
    CHECK(a.read("text.txt") == mpq_bytes("neutral"));
    CHECK(a.read("only.txt") == mpq_bytes("francais"));
    CHECK(a.read("big.bin") == big.data);
}

TEST_CASE("MPQ: a file stored in smaller sectors than the header says is read by its sector table") {
    // As the 3.3.5-era client's enUS/backup-enUS.MPQ: 16 KiB in the header, 4 KiB in its files' tables.
    MpqTestOptions o;
    o.sector_shift = 5;
    MpqTestFile text{"text.bin", compressible(20000), MpqPack::Zlib};
    text.sector_shift = 3;
    text.sector_crc = true;
    MpqTestFile picture{"picture.png", incompressible(17110, 7), MpqPack::Zlib}; // every sector stored as it is
    picture.sector_shift = 3;
    picture.sector_crc = true;
    MpqTestFile secret{"secret.bin", compressible(9000), MpqPack::Bzip2};
    secret.sector_shift = 3;
    secret.encrypted = secret.fix_key = true;
    MpqTestFile usual{"usual.bin", compressible(40000), MpqPack::Zlib}; // the header's own 16 KiB
    const MpqArchive a = MpqArchive::from_memory(make_mpq({text, picture, secret, usual}, o));
    CHECK(a.sector_size() == 16384);
    for (const MpqTestFile& f : {text, picture, secret, usual}) {
        CAPTURE(f.name);
        CHECK(a.read(f.name) == f.data);
    }
}

TEST_CASE("MPQ: version 2 headers, user data and junk before the header") {
    MpqTestFile f{"a.txt", compressible(1200), MpqPack::Bzip2};
    f.encrypted = f.fix_key = true;
    MpqTestOptions v2;
    v2.format_version = 1;
    MpqTestOptions user;
    user.user_data = true;
    MpqTestOptions junk;
    junk.junk = 1024;
    for (const MpqTestOptions& o : {v2, user, junk}) {
        const MpqArchive a = MpqArchive::from_memory(make_mpq({f}, o));
        CHECK(a.format_version() == o.format_version);
        CHECK(a.read("a.txt") == f.data);
    }
}

TEST_CASE("MPQ: what is not supported is refused, saying what it is") {
    auto refusal = [](MpqTestFile f) {
        return error_of([&] { (void)MpqArchive::from_memory(make_mpq({f})).read(f.name); });
    };
    MpqTestFile implode{"i.txt", compressible(900)};
    implode.extra_flags = mpq_flags::kImplode;
    CHECK(contains(refusal(implode), "PKWARE implode"));
    MpqTestFile patch{"p.txt", compressible(900)};
    patch.extra_flags = mpq_flags::kPatch;
    CHECK(contains(refusal(patch), "incremental patch"));
    MpqTestFile huffman{"h.txt", compressible(900), MpqPack::Zlib};
    huffman.mask_override = 0x01;
    CHECK(contains(refusal(huffman), "Huffman"));
    MpqTestFile lzma{"l.txt", compressible(900), MpqPack::Zlib};
    lzma.mask_override = 0x12;
    CHECK(contains(refusal(lzma), "LZMA"));
    // The error names the archive's file and the file.
    CHECK(contains(refusal(huffman), "h.txt"));

    const auto good = make_mpq({MpqTestFile{"a.txt", compressible(900)}});
    auto bad = good;
    bad[12] = std::byte{4}; // format version 5
    CHECK(contains(error_of([&] { (void)MpqArchive::from_memory(bad); }), "format version 5"));
    bad = good;
    mpq_patch_u32(bad, 24, 12); // a hash table of 12 entries
    CHECK(contains(error_of([&] { (void)MpqArchive::from_memory(bad); }), "power of two"));
    bad = good;
    mpq_patch_u32(bad, 24, 0);
    CHECK(contains(error_of([&] { (void)MpqArchive::from_memory(bad); }), "no hash or block table"));
    bad = good;
    mpq_patch_u32(bad, 16, 0x7fffffff); // the hash table past the end
    CHECK(contains(error_of([&] { (void)MpqArchive::from_memory(bad); }), "past the end"));
    CHECK(contains(error_of([] { (void)MpqArchive::from_memory(incompressible(4096, 9)); }), "no MPQ header"));
}

TEST_CASE("MPQ: damaged archives throw, never crash (run it under HAILSTONE_SANITIZE)") {
    MpqTestFile a{"a.txt", compressible(3000), MpqPack::Zlib};
    a.encrypted = true;
    MpqTestFile b{"b.bin", incompressible(1000, 4), MpqPack::Bzip2};
    MpqTestFile c{"c.txt", compressible(600), MpqPack::Bzip2};
    c.single_unit = true;
    const auto good = make_mpq({a, b, c});
    auto try_all = [](std::vector<std::byte> bytes) {
        try {
            const MpqArchive m = MpqArchive::from_memory(std::move(bytes));
            for (const char* name : {"a.txt", "b.bin", "c.txt", "(listfile)"}) {
                try {
                    (void)m.read(name);
                } catch (const std::exception&) {
                }
            }
            (void)m.listfile();
        } catch (const std::exception&) {
        }
    };
    std::mt19937 rng(20261130);
    for (int i = 0; i < 400; ++i) {
        auto bytes = good;
        const int flips = 1 + static_cast<int>(rng() % 4);
        for (int k = 0; k < flips; ++k) bytes[rng() % bytes.size()] = static_cast<std::byte>(rng() & 0xff);
        try_all(std::move(bytes));
    }
    for (std::size_t cut = 0; cut < good.size(); cut += 37)
        try_all(std::vector<std::byte>(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(cut)));
    CHECK(MpqArchive::from_memory(good).read("a.txt") == a.data);
}
