// Runs translator output for the three SSE operations Ghidra models as CALLOTHER and emit.py
// could not lower until now: SQRTPS, PSLLW and PACKSSDW. Six functions in Skyrim contained one
// of them, and all six were left as trap stubs -- harmless on the Mac, where fallback.c
// interprets them, and a frozen game on iOS, where there is no interpreter to fall back to.
//
// The expected values below are the instructions' own, taken from the ISA and not from our
// implementation: the exact root of each lane, a 16-bit shift whose count clears the lane once
// it passes 15, and a signed saturating pack that takes the destination's dwords as the low
// four words and the source's as the high four. A wrong operand choice in emit.py fails here as
// well, because every input register holds a value that would show up in the result.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "rt.h"

uint8_t *MEM;
int64_t rt_budget = 1 << 30;
void rt_call(CPU *c, uint32_t a) { (void)c; fprintf(stderr, "unexpected host call to %#x\n", a); exit(2); }
void rt_fallback(CPU *c, uint32_t a) { rt_call(c, a); }
void rt_trap(CPU *c, int code, uint32_t a) { (void)c; fprintf(stderr, "trap %d at %#x\n", code, a); exit(2); }
void rt_calltrace_dump(void) {}
void rt_lock(void) {}
void rt_unlock(void) {}
uint64_t rt_rdtsc(void) { return 0; }
void rt_cpuid(CPU *c) { (void)c; }

#define STACK_TOP 0x300100u
#define XMM0 4608      // Ghidra's register offsets, which are the regfile's own
#define XMM1 4672

void g_401000(CPU *);   // SQRTPS XMM0, XMM1
void g_401100(CPU *);   // PSLLW  XMM0, 1
void g_401200(CPU *);   // PSLLW  XMM0, 15
void g_401300(CPU *);   // PSLLW  XMM0, 16
void g_401400(CPU *);   // PACKSSDW XMM0, XMM1

typedef union { uint32_t u[4]; float f[4]; uint16_t w[8]; } Vec;

static int failures;

// XMM0 is the destination of every instruction here, so it is seeded with a value that must not
// survive where the instruction reads its source from elsewhere.
static Vec run2(void (*fn)(CPU *), Vec dst, Vec src) {
    static CPU cpu;
    memset(&cpu, 0, sizeof cpu);
    memcpy(MEM + STACK_TOP, &(uint32_t){0}, 4);
    ST(cpu.r + 16, STACK_TOP, 4);
    memcpy(cpu.r + XMM0, &dst, 16);
    memcpy(cpu.r + XMM1, &src, 16);
    fn(&cpu);
    Vec out;
    memcpy(&out, cpu.r + XMM0, 16);
    return out;
}

static void check_f(const char *what, Vec got, const float *want) {
    for (int i = 0; i < 4; i++) {
        int ok = isnan(want[i]) ? isnan(got.f[i]) : got.f[i] == want[i];
        if (!ok) {
            printf("FAIL %-44s lane %d: got %g, want %g\n", what, i, (double)got.f[i], (double)want[i]);
            failures++;
            return;
        }
    }
    printf("ok   %-44s %g %g %g %g\n", what, (double)got.f[0], (double)got.f[1], (double)got.f[2], (double)got.f[3]);
}

static void check_w(const char *what, Vec got, const uint16_t *want) {
    for (int i = 0; i < 8; i++) {
        if (got.w[i] != want[i]) {
            printf("FAIL %-44s word %d: got %#06x, want %#06x\n", what, i, got.w[i], want[i]);
            failures++;
            return;
        }
    }
    printf("ok   %-44s %04x %04x %04x %04x %04x %04x %04x %04x\n", what,
           got.w[0], got.w[1], got.w[2], got.w[3], got.w[4], got.w[5], got.w[6], got.w[7]);
}

int main(void) {
    MEM = calloc(0x600000, 1);

    // --- SQRTPS: all four lanes, exactly, and from the SOURCE register ---------------------
    Vec junk = {.f = {-7.0f, -7.0f, -7.0f, -7.0f}};
    Vec squares = {.f = {4.0f, 9.0f, 16.0f, 25.0f}};
    check_f("sqrtps: four exact roots", run2(g_401000, junk, squares), (const float[]){2, 3, 4, 5});

    // A negative lane is NaN, zero stays zero, and the rest are still rooted: the instruction
    // raises a flag we do not model, it does not skip the lane.
    Vec mixed = {.f = {-1.0f, 0.0f, 0.25f, 2.25f}};
    check_f("sqrtps: negative lane is NaN", run2(g_401000, junk, mixed), (const float[]){NAN, 0.0f, 0.5f, 1.5f});

    // --- PSLLW: eight 16-bit lanes, one count -----------------------------------------------
    Vec words = {.w = {0x1234, 0x8001, 0xffff, 0x0001, 0x4000, 0x7fff, 0x0000, 0xaaaa}};
    Vec unused = {.w = {7, 7, 7, 7, 7, 7, 7, 7}};
    check_w("psllw 1: each word, bits lost at the top", run2(g_401100, words, unused),
            (const uint16_t[]){0x2468, 0x0002, 0xfffe, 0x0002, 0x8000, 0xfffe, 0x0000, 0x5554});
    check_w("psllw 15: only the low bit survives", run2(g_401200, words, unused),
            (const uint16_t[]){0x0000, 0x8000, 0x8000, 0x8000, 0x0000, 0x8000, 0x0000, 0x0000});
    // 16 is past the width: the instruction clears the lane rather than wrapping the count,
    // which is where C's own shift would be undefined.
    check_w("psllw 16: every word cleared", run2(g_401300, words, unused),
            (const uint16_t[]){0, 0, 0, 0, 0, 0, 0, 0});

    // --- PACKSSDW: signed saturation, destination low, source high ---------------------------
    Vec lo = {.u = {0x00007fff, 0x00008000, 0x00000000, 0xffff8000}};   // 32767, 32768, 0, -32768
    Vec hi = {.u = {0xffff7fff, 0x7fffffff, 0x80000000, 0xffffffff}};   // -32769, max, min, -1
    check_w("packssdw: saturated, dest low and src high", run2(g_401400, lo, hi),
            (const uint16_t[]){0x7fff, 0x7fff, 0x0000, 0x8000, 0x8000, 0x7fff, 0x8000, 0xffff});

    printf(failures ? "\n%d check(s) failed\n" : "\nall checks passed\n", failures);
    return failures ? 1 : 0;
}
