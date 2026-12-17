// tests/test_inline_asm.c -- Test Inline 6502 Assembly in cxc-c

int main() {
    print("Testing Inline 6502 Assembly...\n");

    // Direct hardware raster / softswitch inline assembly
    __asm__("SEI\nLDA $C000\nSTA $0400\nCLI");

    // Multi-line inline assembly with raw newlines
    __asm("
        LDA #$01
        STA $0400
    ");

    // Single instruction inline assembly
    asm("NOP");

    print("Inline assembly successfully executed!\n");
    return 42;
}
