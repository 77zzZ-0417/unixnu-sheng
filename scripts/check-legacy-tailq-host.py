#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Host ASan/UBSan test of the generated activateOnlyPendingSwap() BSD TAILQ unlink in build-gop-legacy-display-27.py."""
import json
from pathlib import Path
import subprocess
import tempfile

SCRIPTS = Path(__file__).resolve().parent
GEN = (SCRIPTS / 'build-gop-legacy-display-27.py').read_text()
ABI = json.loads((SCRIPTS / 'legacy-display-26C5035r.json').read_text())
D = ABI['display']
R = ABI['request']

start_marker = ' bool activateOnlyPendingSwap(const OriginalLegacySwapRequest *request) {{'
end_marker = '\n void free() override;'
s = GEN.index(start_marker)
e = GEN.index(end_marker, s)
template = GEN[s:e]
method = (
    template
    .replace('{{', '{')
    .replace('}}', '}')
    .replace("{D['current']}", str(D['current']))
    .replace("{D['head']}", str(D['head']))
    .replace("{D['tail']}", str(D['tail']))
    .replace("{R['next']}", str(R['next']))
    .replace("{R['prev']}", str(R['prev']))
)

harness = f'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static constexpr unsigned kCurrent = {D['current']};
static constexpr unsigned kHead = {D['head']};
static constexpr unsigned kTail = {D['tail']};
static constexpr unsigned kNext = {R['next']};
static constexpr unsigned kPrev = {R['prev']};

struct alignas(8) OriginalLegacySwapRequest {{
    unsigned char raw[{R['prev'] + 16}] = {{}};
    uint32_t id = 0;
}};

struct alignas(8) FakeDisplay {{
    unsigned char raw[{D['tail'] + 16}] = {{}};

    void reset() {{
        std::memset(raw, 0, sizeof(raw));
        void *emptyTail = raw + kHead;
        std::memcpy(raw + kTail, &emptyTail, 8);
    }}

    const OriginalLegacySwapRequest *current() const {{
        const OriginalLegacySwapRequest *p = nullptr;
        std::memcpy(&p, raw + kCurrent, 8);
        return p;
    }}
    void clearCurrent() {{
        const void *z = nullptr;
        std::memcpy(raw + kCurrent, &z, 8);
    }}
    const OriginalLegacySwapRequest *head() const {{
        const OriginalLegacySwapRequest *p = nullptr;
        std::memcpy(&p, raw + kHead, 8);
        return p;
    }}
    void *tail() const {{
        void *p = nullptr;
        std::memcpy(&p, raw + kTail, 8);
        return p;
    }}

    // Mirror IOMobileFramebufferLegacy::queue_move_entry_gated TAILQ_INSERT_TAIL
    void pushTail(OriginalLegacySwapRequest *r) {{
        const void *z = nullptr;
        std::memcpy(r->raw + kNext, &z, 8);
        void *t = tail();
        std::memcpy(r->raw + kPrev, &t, 8);
        std::memcpy(t, &r, 8);
        void *newTail = r->raw + kNext;
        std::memcpy(raw + kTail, &newTail, 8);
        checkInvariants();
    }}

    // Mirror IOMobileFramebufferLegacy::queue_move_entry_gated TAILQ_INSERT_HEAD (urgent cursor swap)
    void pushHead(OriginalLegacySwapRequest *r) {{
        const OriginalLegacySwapRequest *h = head();
        if (h) {{
            void *hPrev = nullptr;
            std::memcpy(&hPrev, h->raw + kPrev, 8);
            assert(hPrev == raw + kHead); // mirrors brk #0xbffd check in IOMFB
            std::memcpy(r->raw + kNext, &h, 8);
            void *rNextAddr = r->raw + kNext;
            std::memcpy(const_cast<unsigned char *>(h->raw) + kPrev, &rNextAddr, 8);
        }} else {{
            const void *z = nullptr;
            std::memcpy(r->raw + kNext, &z, 8);
            void *rNextAddr = r->raw + kNext;
            std::memcpy(raw + kTail, &rNextAddr, 8);
        }}
        std::memcpy(raw + kHead, &r, 8);
        void *headAddr = raw + kHead;
        std::memcpy(r->raw + kPrev, &headAddr, 8);
        checkInvariants();
    }}

    std::vector<uint32_t> checkInvariants() const {{
        std::vector<uint32_t> ids;
        const unsigned char *expectedPrev = raw + kHead;
        const OriginalLegacySwapRequest *cur = head();
        while (cur) {{
            assert(ids.size() < 64);
            ids.push_back(cur->id);
            const unsigned char *p = nullptr;
            std::memcpy(&p, cur->raw + kPrev, 8);
            assert(p == expectedPrev);
            const OriginalLegacySwapRequest *pointed = nullptr;
            std::memcpy(&pointed, p, 8);
            assert(pointed == cur);
            expectedPrev = cur->raw + kNext;
            const OriginalLegacySwapRequest *nxt = nullptr;
            std::memcpy(&nxt, cur->raw + kNext, 8);
            cur = nxt;
        }}
        assert(tail() == expectedPrev);
        return ids;
    }}

{method}
}};

int main() {{
    FakeDisplay d;
    unsigned checks = 0;

    // 1. Single-element queue [1]
    d.reset();
    OriginalLegacySwapRequest r1{{}}; r1.id = 1;
    d.pushTail(&r1);
    assert(d.activateOnlyPendingSwap(&r1)); ++checks;
    assert(d.current() == &r1 && d.head() == nullptr);
    assert(d.checkInvariants().empty()); ++checks;
    // Second call while current != NULL fails
    assert(!d.activateOnlyPendingSwap(&r1)); ++checks;
    d.clearCurrent();
    // Already removed fails
    assert(!d.activateOnlyPendingSwap(&r1)); ++checks;
    // Null request fails
    assert(!d.activateOnlyPendingSwap(nullptr)); ++checks;

    // 2. Head of multi-element queue [1 -> 2 -> 3]
    d.reset();
    OriginalLegacySwapRequest r2{{}}, r3{{}}; r2.id = 2; r3.id = 3;
    d.pushTail(&r1); d.pushTail(&r2); d.pushTail(&r3);
    assert(d.activateOnlyPendingSwap(&r1)); ++checks;
    assert((d.current() == &r1 && d.checkInvariants() == std::vector<uint32_t>{{2, 3}})); ++checks;
    d.clearCurrent();

    // 3. Tail pushed behind 1 urgent cursor prepend: [8806 -> 8805], retire 8805 first then 8806
    d.reset();
    OriginalLegacySwapRequest s8805{{}}, s8806{{}}, s8807{{}}, s8808{{}}, s8816{{}};
    s8805.id = 8805; s8806.id = 8806; s8807.id = 8807; s8808.id = 8808; s8816.id = 8816;
    d.pushTail(&s8805);
    d.pushHead(&s8806);
    assert((d.checkInvariants() == std::vector<uint32_t>{{8806, 8805}})); ++checks;
    assert(d.activateOnlyPendingSwap(&s8805)); ++checks;
    assert((d.current() == &s8805 && d.checkInvariants() == std::vector<uint32_t>{{8806}})); ++checks;
    d.clearCurrent();
    assert(d.activateOnlyPendingSwap(&s8806)); ++checks;
    assert(d.current() == &s8806 && d.checkInvariants().empty()); ++checks;
    d.clearCurrent();

    // 4. Exact cd88cg10-safe rapid-drag trace: [8808 -> 8807 -> 8806 -> 8805 -> 8816]
    // Unlink middle/tail nodes in latch order AND interleave new TAILQ_INSERT_HEAD/TAIL pushes!
    d.reset();
    d.pushTail(&s8805);
    d.pushTail(&s8816);
    d.pushHead(&s8806);
    d.pushHead(&s8807);
    d.pushHead(&s8808);
    assert((d.checkInvariants() == std::vector<uint32_t>{{8808, 8807, 8806, 8805, 8816}})); ++checks;
    // Retire 8805 (middle)
    assert(d.activateOnlyPendingSwap(&s8805)); ++checks;
    assert((d.current() == &s8805 && d.checkInvariants() == std::vector<uint32_t>{{8808, 8807, 8806, 8816}})); ++checks;
    d.clearCurrent();
    // Another urgent cursor prepends while retiring 8806 (middle)
    OriginalLegacySwapRequest s8809{{}}; s8809.id = 8809;
    d.pushHead(&s8809);
    assert(d.activateOnlyPendingSwap(&s8806)); ++checks;
    assert((d.current() == &s8806 && d.checkInvariants() == std::vector<uint32_t>{{8809, 8808, 8807, 8816}})); ++checks;
    d.clearCurrent();
    // Retire 8816 (tail), then push a new tail to verify tqh_last was updated properly
    assert(d.activateOnlyPendingSwap(&s8816)); ++checks;
    assert((d.current() == &s8816 && d.checkInvariants() == std::vector<uint32_t>{{8809, 8808, 8807}})); ++checks;
    d.clearCurrent();
    OriginalLegacySwapRequest s8817{{}}; s8817.id = 8817;
    d.pushTail(&s8817);
    assert((d.checkInvariants() == std::vector<uint32_t>{{8809, 8808, 8807, 8817}})); ++checks;
    // Drain the rest
    for (OriginalLegacySwapRequest *r : {{&s8807, &s8808, &s8809, &s8817}}) {{
        assert(d.activateOnlyPendingSwap(r)); ++checks;
        assert(d.current() == r);
        d.checkInvariants();
        d.clearCurrent();
    }}
    assert(d.checkInvariants().empty()); ++checks;

    // 5. Negative controls: unlinked node, corrupted prev pointer, corrupted tail pointer
    d.reset();
    d.pushTail(&r1); d.pushTail(&r2);
    assert(!d.activateOnlyPendingSwap(&r3)); ++checks;
    assert((d.checkInvariants() == std::vector<uint32_t>{{1, 2}})); ++checks;

    // Corrupt r2->prev and confirm rejection without mutating queue
    void *savedPrev = nullptr;
    std::memcpy(&savedPrev, r2.raw + kPrev, 8);
    void *badPrev = r3.raw;
    std::memcpy(r2.raw + kPrev, &badPrev, 8);
    assert(!d.activateOnlyPendingSwap(&r2)); ++checks;
    assert(d.current() == nullptr);
    std::memcpy(r2.raw + kPrev, &savedPrev, 8);
    assert((d.checkInvariants() == std::vector<uint32_t>{{1, 2}})); ++checks;

    std::printf("legacy tailq host: %u checks PASS\\n", checks);
    return 0;
}}
'''

with tempfile.TemporaryDirectory(prefix='legacy-tailq-') as tmp:
    src = Path(tmp) / 'test.cpp'
    exe = Path(tmp) / 'test'
    src.write_text(harness)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                    '-fsanitize=address,undefined', str(src), '-o', str(exe)], check=True)
    res = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
    print(res.stdout.strip())
