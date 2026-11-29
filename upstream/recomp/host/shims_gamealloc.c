// Skyrim's own allocator, optionally replaced by this heap.
//
// The engine allocates two 256 MB blocks at startup and, when the first fills, allocates more --
// which is the documented cause of its freezes, long loading screens and crashes, and what the
// community's memory patch (SKSE/SSME) enlarges and what Crash Fixes' UseOSAllocators replaces
// with plain malloc outright. Our frame reports show the same thing from the inside: a 377 ms
// frame in which the guest heap grew by 273 MB and took 40,000 page faults.
//
// We are in a better position than a Windows mod: HeapAlloc is already ours, so routing the
// engine's own manager here means one allocator for everything, and no blocks to overflow.
//
// MemoryManager::Allocate and ::Deallocate were identified from the translation rather than from a
// published address: every VirtualAlloc the game makes is in this one module (0xa4c534-0xa4f870),
// 0xa48d60 is its most-called function (5,598 call sites, reads the TLS array and indexes
// per-thread bins) and 0xa487b0 the second (4,900 sites, takes a pointer and compares it against a
// block's bounds). Their RET immediates give the shape: RET 0xc, so three stack arguments, and
// RET 0x8, so two.
//
// Measured, and it does not pay: six interleaved runs put the frame median at 38.8 ms with the
// game's own allocator against 39.8 with ours, hitches at 4323 ms against 5100, and the footprint
// 245 MiB higher, because this heap's power-of-two size classes round a request up further than
// the engine's pools do. The mods' version of this fix addresses a Windows problem we do not have:
// allocation here was never slow (a bump pointer, and nothing is zeroed), so there was nothing to
// win. Kept, off, because the mechanism is sound and a better heap could change the answer.
//
// FNV_GAME_ALLOC=1 takes over; unset, every call is handed straight back to the translation, so
// the default build behaves exactly as before. FNV_TRACE_GAMEALLOC=1 prints the first arguments
// seen, which is how the signature gets confirmed by observation instead of by assumption.
#include <stdio.h>
#include <stdlib.h>
#include "shims.h"

void g_orig_a48d60(CPU *c);      // MemoryManager::Allocate   (thiscall, 3 args)
void g_orig_a487b0(CPU *c);      // MemoryManager::Deallocate (thiscall, 2 args)
int gheap_owns(uint32_t q);

static int taking_over(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("FNV_GAME_ALLOC"); on = e && *e != '0'; }
    return on;
}
static int tracing(void) {
    static int on = -1;
    if (on < 0) on = getenv("FNV_TRACE_GAMEALLOC") != NULL;
    return on;
}
// A guest function returns by popping the return address and, for a stdcall-style callee, the
// arguments with it. Doing that by hand is the whole of the ABI here.
static void guest_return(CPU *c, uint32_t eax, int arg_bytes) {
    uint32_t esp = REG(c, R_ESP);
    ST(c->r + 644, G32(esp), 4);                 // EIP, as the translated RET would leave it
    SETREG(c, R_EAX, eax);
    SETREG(c, R_ESP, esp + 4 + (uint32_t)arg_bytes);
}

void g_a48d60(CPU *c) {
    uint32_t esp = REG(c, R_ESP), size = G32(esp + 4), alignment = G32(esp + 8), aligned = G32(esp + 12);
    if (tracing()) {
        static int n;
        if (n++ < 24) fprintf(stderr, "[gamealloc] Allocate(size=%u, arg2=%#x, arg3=%#x) this=%#x\n",
                              size, alignment, aligned, REG(c, R_ECX));
    }
    // Anything whose alignment this heap does not already guarantee goes back to the engine: its
    // blocks can satisfy it and ours would have to lie about where a block begins.
    if (!taking_over() || (aligned && alignment > 16) || alignment > 16) { g_orig_a48d60(c); return; }
    guest_return(c, size ? gmalloc(size) : 0, 12);
}

void g_a487b0(CPU *c) {
    uint32_t esp = REG(c, R_ESP), ptr = G32(esp + 4);
    if (tracing()) {
        static int n;
        if (n++ < 24) fprintf(stderr, "[gamealloc] Deallocate(ptr=%#x, arg2=%#x) ours=%d\n",
                              ptr, G32(esp + 8), gheap_owns(ptr));
    }
    // A pointer this heap never handed out belongs to the engine's own blocks -- which is normal
    // while taking over, and the only safe answer is to let the engine free it.
    if (!taking_over() || !ptr || !gheap_owns(ptr)) { g_orig_a487b0(c); return; }
    gfree(ptr);
    guest_return(c, 0, 8);
}
