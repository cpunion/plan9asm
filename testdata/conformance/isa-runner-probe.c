#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(__x86_64__)

#include <cpuid.h>

int main(void) {
    unsigned eax, ebx, ecx, edx;
    if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx))
        return EXIT_FAILURE;

    if (!(ecx & bit_XSAVE) || !(ecx & bit_OSXSAVE)) {
        puts("XSAVE OS support: unavailable");
        return EXIT_SUCCESS;
    }
    asm volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    uint64_t xcr0 = ((uint64_t)edx << 32) | eax;
    printf("XSAVE OS support: available, XCR0=%#llx\n", (unsigned long long)xcr0);

    __cpuid_count(7, 0, eax, ebx, ecx, edx);
    if ((ebx & bit_AVX512F) && (xcr0 & 0xe6) == 0xe6) {
        asm volatile("vpxord %%zmm0, %%zmm0, %%zmm0" ::: "xmm0");
        puts("AVX-512F instruction: executed");
    } else {
        puts("AVX-512F instruction: unavailable");
    }

    __cpuid_count(0x0d, 1, eax, ebx, ecx, edx);
    unsigned capabilities = eax;
    uint64_t image[72] __attribute__((aligned(64))) = {0};
    if (capabilities & 1) {
        asm volatile("xsaveopt %0" : "+m"(image) : "a"(0), "d"(0) : "memory");
        puts("XSAVEOPT: executed");
    } else {
        puts("XSAVEOPT: unavailable");
    }
    if (capabilities & 2) {
        asm volatile("xsavec %0" : "+m"(image) : "a"(0), "d"(0) : "memory");
        if (image[65] != (UINT64_C(1) << 63))
            return EXIT_FAILURE;
        asm volatile("xrstor %0" :: "m"(image), "a"(0), "d"(0) : "memory");
        puts("Compacted XSAVEC/XRSTOR: executed");
    } else {
        puts("Compacted XSAVEC/XRSTOR: unavailable");
    }
    return EXIT_SUCCESS;
}

#elif defined(__aarch64__)

#include <setjmp.h>
#include <signal.h>

// The SVE words are the results of assembling the corresponding Go 1.27
// mnemonics with GOEXPERIMENT=simd. These probes check execution eligibility.
#define FOR_EACH_ARM_PROBE(X) \
    X(nop, 0xd503201f) X(ptrue, 0x2518e3e0) \
    X(addpt_pred, 0x04c406ed) X(addpt, 0x04e708d7) \
    X(subpt_pred, 0x04c506ed) X(subpt, 0x04e70cd7) \
    X(madpt, 0x44c6d8f7) X(mlapt, 0x44c7d0d7) \
    X(addqp, 0x04a07822) X(addsubp, 0x04a07c22) \
    X(sdot_b_to_h, 0x44400022) X(udot_b_to_h, 0x44400422) \
    X(sdot_b_to_h_lane, 0x44280022) X(udot_b_to_h_lane, 0x44280422) \
    X(fmmla_h_to_s, 0x6427e4d7) X(fmmla_h_to_h, 0x64a7e0d7) \
    X(bfmmla_h_to_h, 0x64e7e0d7)
#define DEFINE_PROBE(name, word) \
    static void name(void) { asm volatile(".inst " #word ::: "v2", "v13", "v23"); }
FOR_EACH_ARM_PROBE(DEFINE_PROBE)

static sigjmp_buf probe_context;

static void on_illegal_instruction(int signum) {
    siglongjmp(probe_context, signum);
}

static int execute(void (*probe)(void)) {
    if (sigsetjmp(probe_context, 1))
        return 0;
    probe();
    return 1;
}

int main(void) {
    struct sigaction action = {.sa_handler = on_illegal_instruction};
    if (sigemptyset(&action.sa_mask) != 0 || sigaction(SIGILL, &action, NULL) != 0)
        return EXIT_FAILURE;
    if (!execute(nop))
        return EXIT_FAILURE;

#define REPORT_PROBE(name, word) \
    printf("%s: %s\n", #name, execute(name) ? "executed" : "SIGILL");
    FOR_EACH_ARM_PROBE(REPORT_PROBE)
    return EXIT_SUCCESS;
}

#else
#error No ISA probe defined for this runner
#endif
