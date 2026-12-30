// SPDX-License-Identifier: GPL-2.0-or-later
// The fast lookup must agree with Win98 enumeration, even after a child
// is unlinked while there is still a handle to its old slot.
#include "registry.h"
#include "win98_ansi.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using Registry::Missing;
using Registry::Store;
using Registry::U;

static U openKey(Store &store, U parent, const char *name, bool create) {
    bool created = false;
    U child = Missing;
    assert(store.Open(parent, name, create, child, created) == 0);
    assert(created == create && child != Missing);
    return child;
}

static void checkOrder(const Store &store, U parent, const std::vector<U> &order) {
    U current = store.nodes[parent].child;
    for (U slot : order) {
        assert(slot == current && store.nodes[slot].parent == parent);
        assert(store.nodes[slot].used && !store.nodes[slot].deleted);
        current = store.nodes[slot].sibling;
    }
    assert(current == Missing);
    U value = Missing;
    assert(store.EnumKey(parent, U(order.size()), value) == 259);
    for (U i : {0u, U(order.size() / 2), U(order.size() - 1)})
        assert(store.EnumKey(parent, i, value) == 0 && value == order[i]);
}

// Replay writes to the same key, delete an ancestor, reuse slots and
// recreate the path. A cached slot must not survive the deletion.
static void replay() {
    struct Memory : Registry::Storage {
        std::vector<unsigned char> bytes;
        U Size() override { return U(bytes.size()); }
        bool Load(unsigned char *out, U n) override {
            if (n != Size()) return false;
            memcpy(out, bytes.data(), n);
            return true;
        }
        bool Save(const unsigned char *in, U n) override {
            bytes.assign(in, in + n);
            return true;
        }
    } memory;
    Registry::Attach(&memory);
    Store first;
    assert(!Registry::Restore(first));
    U key = openKey(first, first.roots[2], "Scratch\\Leaf", true);
    assert(!first.Set(key, "old", 1, "old", 4));
    assert(!first.Set(key, "temp", 1, "gone", 5));
    assert(!first.DeleteValue(key, "temp"));
    assert(!first.DeleteKey(first.roots[2], "Scratch"));
    openKey(first, first.roots[2], "Reuse", true);
    key = openKey(first, first.roots[2], "Scratch\\Leaf", true);
    assert(!first.Set(key, "new", 1, "new", 4));
    assert(Registry::Flush() && !memory.bytes.empty());
    Registry::Unrecorded ignore;
    Store second;
    assert(!Registry::Restore(second));
    Registry::Attach(nullptr);
    key = openKey(second, second.roots[2], "Scratch\\Leaf", false);
    const Registry::Value *value = nullptr;
    assert(second.Query(key, "old", value) == 2);
    assert(!second.Query(key, "new", value) && value->size == 4 && !memcmp(value->data, "new", 4));
    assert(second.Query(openKey(second, second.roots[2], "Reuse", false), "new", value) == 2);
    static unsigned observed;
    assert(Registry::Observe([](U kind, const char *path, const char *) {
        if (kind == 3 && !strcmp(path, "HKEY_LOCAL_MACHINE\\Scratch\\Leaf")) ++observed;
    }));
    {
        Registry::Unrecorded noJournal;
        assert(!second.Set(key, "x", 1, "x", 2));
        assert(observed == 1);
    }
}

int main() {
    Registry::Unrecorded ignore;
    Store store;
    const U root = store.roots[2];
    const U classes = openKey(store, root, "software\\CLASSES", false);
    assert(classes == store.roots[0]);
    const U parent = openKey(store, classes, "TestIndex", true);
    const U other = openKey(store, classes, "OtherIndex", true);
    std::vector<U> order;
    // More names than buckets, spanning several allocation blocks.
    for (unsigned i = 0; i < 35000; ++i)
        order.push_back(openKey(store, parent, ("Test." + std::to_string(i)).c_str(), true));
    for (unsigned i = 0; i < order.size(); ++i) {
        const auto name = "tEST." + std::to_string(i);
        assert(openKey(store, parent, name.c_str(), false) == order[i]);
        if (!(i % 97)) assert(openKey(store, other, name.c_str(), true) != order[i]);
    }
    checkOrder(store, parent, order);
    // Unlink the first, an interior node, and the tail, then reuse slots.
    for (U i : {34999u, 17000u, 0u}) {
        assert(store.DeleteKey(parent, store.nodes[order[i]].name) == 0);
        order.erase(order.begin() + i);
    }
    checkOrder(store, parent, order);
    const U old = openKey(store, parent, "Old", true);
    const U leaf = openKey(store, old, "child\\leaf", true);
    ++store.nodes[leaf].references;
    assert(store.DeleteKey(parent, "OLD") == 0);
    bool created = false;
    U key = Missing;
    assert(store.Open(leaf, "", false, key, created) == 1018);
    assert(store.Open(parent, "old\\Child", false, key, created) == 2);
    order.push_back(openKey(store, parent, "Old", true));
    assert(openKey(store, order.back(), "Child\\Leaf", true) != leaf);
    store.Release(leaf);
    order.push_back(openKey(store, parent, "Last", true));
    checkOrder(store, parent, order);

    // DBCS trail 'a' and 'A' collide in a case-folded bucket, but Win98
    // treats them as distinct. A trailing 0x5c is not a path separator.
    unsigned char bytes[1100] = {};
    bytes[16] = 16;
    bytes[32 + 2 * 0x81 + 1] = 1;
    Win98Ansi::dbcs = {bytes, sizeof bytes};
    for (unsigned page : {936u, 950u}) {
        Win98Ansi::chinesePage = page;
        const U base = openKey(store, parent, std::to_string(page).c_str(), true);
        const U a = openKey(store, base, "\x81\x41", true);
        const U b = openKey(store, base, "\x81\x61", true);
        const U c = openKey(store, base, "\x81\x5c" "Name", true);
        assert(a != b && b != c && a != c);
        assert(openKey(store, base, "\x81\x5c" "nAME", false) == c);
        assert(store.DeleteKey(base, "\x81\x61") == 0);
        assert(openKey(store, base, "\x81\x41", false) == a);
        assert(store.Open(base, "\x81\x61", false, key, created) == 2);
        checkOrder(store, base, {a, c});
        assert(store.DeleteKey(base, "") == 0);
    }
    Win98Ansi::dbcs = {};
    checkOrder(store, parent, order);
    assert(store.DeleteKey(classes, "TestIndex") == 0);
    assert(store.Open(classes, "TestIndex", false, key, created) == 2);
    assert(openKey(store, other, "Test.0", false) != Missing);
    replay();
    std::puts("Registry lookup OK: 35000 subkeys, ordering, aliases, deletion, slot reuse, GBK and Big5");
}
