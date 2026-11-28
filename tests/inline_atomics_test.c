// Runs translator output for `CALL dword ptr [IAT slot]` on the five interlocked imports.
// The point of the inlining is that no host call happens, so rt_call here is a failure witness:
// it records the target and the test asserts when it was and was not reached.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rt.h"

uint8_t *MEM;
int64_t rt_budget = 1 << 30;
uint32_t rt_call_target;
int rt_call_count;
void rt_call(CPU *c, uint32_t a) { (void)c; rt_call_target = a; rt_call_count++; }
void rt_fallback(CPU *c, uint32_t a) { rt_call(c, a); }
void rt_trap(CPU *c, int code, uint32_t a) { (void)c; fprintf(stderr, "trap %d at %#x\n", code, a); exit(2); }
void rt_calltrace_dump(void) {}
void rt_lock(void) {}
void rt_unlock(void) {}
uint64_t rt_rdtsc(void) { return 0; }
void rt_cpuid(CPU *c) { (void)c; }

#define SLOT_INC 0x402300u
#define SLOT_DEC 0x402304u
#define SLOT_XCHG 0x402308u
#define SLOT_XADD 0x40230cu
#define SLOT_CMPXCHG 0x402310u
#define THUNK 0xfee00040u
#define STACK_TOP 0x300100u
#define CELL 0x403000u

void g_401000(CPU *);   // InterlockedIncrement(cell)
void g_401100(CPU *);   // InterlockedDecrement(cell)
void g_401200(CPU *);   // InterlockedExchange(cell, 0x1234)
void g_401300(CPU *);   // InterlockedExchangeAdd(cell, 0x10)
void g_401400(CPU *);   // InterlockedCompareExchange(cell, 0x99, 7)

static int failures;
static void check(const char *what, uint32_t got, uint32_t want) {
    if (got == want) printf("ok   %-42s %#x\n", what, got);
    else { printf("FAIL %-42s got %#x, want %#x\n", what, got, want); failures++; }
}

// one call, with the arguments the caller would have pushed (right to left)
static CPU run(void (*fn)(CPU *), uint32_t cell, const uint32_t *args, int nargs) {
    static CPU cpu;
    memset(&cpu, 0, sizeof cpu);
    uint32_t esp = STACK_TOP;
    for (int i = nargs - 1; i >= 0; i--) { esp -= 4; memcpy(MEM + esp, &args[i], 4); }
    ST(cpu.r + 16, esp, 4);
    rt_call_count = 0; rt_call_target = 0;
    memcpy(MEM + CELL, &cell, 4);
    fn(&cpu);
    return cpu;
}
static uint32_t cell(void) { uint32_t v; memcpy(&v, MEM + CELL, 4); return v; }
static uint32_t eax(CPU *c) { return (uint32_t)LD(c->r + 0, 4); }
static uint32_t esp(CPU *c) { return (uint32_t)LD(c->r + 16, 4); }

int main(void) {
    MEM = calloc(0x600000, 1);
    for (uint32_t s = SLOT_INC; s <= SLOT_CMPXCHG; s += 4) memcpy(MEM + s, &(uint32_t){THUNK}, 4);

    uint32_t one[1] = {CELL}, two[2] = {CELL, 0x1234}, add[2] = {CELL, 0x10};
    uint32_t cx[3] = {CELL, 0x99, 7};

    CPU c = run(g_401000, 41, one, 1);
    check("increment: cell", cell(), 42);
    check("increment: returns the new value", eax(&c), 42);
    // stdcall: the callee pops the return address and its one argument, then RET pops again
    check("increment: stack unwound", esp(&c), STACK_TOP + 4);
    check("increment: no host call", (uint32_t)rt_call_count, 0);

    c = run(g_401100, 41, one, 1);
    check("decrement: cell", cell(), 40);
    check("decrement: returns the new value", eax(&c), 40);

    c = run(g_401200, 41, two, 2);
    check("exchange: cell", cell(), 0x1234);
    check("exchange: returns the old value", eax(&c), 41);
    check("exchange: stack unwound", esp(&c), STACK_TOP + 4);

    c = run(g_401300, 41, add, 2);
    check("exchange-add: cell", cell(), 41 + 0x10);
    check("exchange-add: returns the old value", eax(&c), 41);

    c = run(g_401400, 7, cx, 3);
    check("compare-exchange hit: cell", cell(), 0x99);
    check("compare-exchange hit: returns the old value", eax(&c), 7);
    check("compare-exchange hit: stack unwound", esp(&c), STACK_TOP + 4);
    c = run(g_401400, 8, cx, 3);
    check("compare-exchange miss: cell untouched", cell(), 8);
    check("compare-exchange miss: returns the old value", eax(&c), 8);
    check("compare-exchange: no host call", (uint32_t)rt_call_count, 0);

    // an unaligned guest address has no ARM64 atomic: that one goes through the import after all
    uint32_t odd[1] = {CELL + 1};
    c = run(g_401000, 41, odd, 1);
    check("unaligned: falls back to the import", (uint32_t)rt_call_count, 1);
    check("unaligned: with the slot's thunk", rt_call_target, THUNK);
    check("unaligned: cell untouched", cell(), 41);

    printf(failures ? "\n%d check(s) failed\n" : "\nall checks passed\n", failures);
    return failures ? 1 : 0;
}
