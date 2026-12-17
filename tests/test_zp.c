// Test explicit Zero-Page binding (__zp, __at($xx)) and 8-bit native types (uint8_t, int8_t)

__zp(0x80) int screen_ptr;
uint8_t strobe __at(0x82);
__zp int auto_counter;

int main() {
    __zp(0x84) int local_zp;
    
    screen_ptr = 0x0400;
    strobe = 0x55;
    auto_counter = 10;
    local_zp = 42;

    screen_ptr += 40;
    strobe = strobe + 1;
    auto_counter = auto_counter + local_zp;

    print(auto_counter);
    return auto_counter;
}
