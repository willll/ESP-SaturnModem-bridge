// Shows what the modem in the cartridge slot answers where Japanese SegaNet games look for the Japanese modem: their
// loader reads one byte at 0x25885029 and wants 0x11 (see docs/modem-japan.md).
// It only reads from the modem, and never writes to it. A and B send the console its commands to switch the modem on and
// off, as the US software does before it uses the modem: the Japanese loader reads the ID without that.
//
// Build with SaturnRingLib, one job at a time (its clean step races the build): make -j1 all SRL_INSTALL_ROOT=<its folder>
// The disc is then BuildDrop/modem_id.cue.
#include <srl.hpp>

static constexpr uint32_t ModemId = 0x25885029;
static constexpr uint32_t Registers = 0x25885001;  // the Japanese modem's, one every 4 bytes
static constexpr uint32_t SerialPort = 0x25895001; // the same on both modems, one register every 4 bytes

static uint8_t Read(uint32_t address)
{
    return *reinterpret_cast<volatile uint8_t *>(address);
}

// 0x0A switches the modem on, 0x0B off. The library's own commands are sent from interrupts, so these are held.
static void ConsoleCommand(uint8_t command)
{
    volatile uint8_t *const busy = reinterpret_cast<volatile uint8_t *>(0x20100063);
    uint32_t mask;
    __asm__ volatile("stc sr,%0" : "=r"(mask));
    __asm__ volatile("ldc %0,sr" : : "r"(mask | 0xf0));
    while (*busy & 1) {}
    *busy = 1;
    *reinterpret_cast<volatile uint8_t *>(0x2010001f) = command;
    while (*busy & 1) {}
    __asm__ volatile("ldc %0,sr" : : "r"(mask));
}

// Print() itself shows %02X in decimal.
static void PrintHex(int x, int y, uint32_t value, int digits)
{
    char text[9] = {};
    for (int i = digits - 1; i >= 0; i--, value >>= 4) text[i] = "0123456789ABCDEF"[value & 15];
    SRL::Debug::Print(x, y, "%s", text);
}

// False if every value is FF: nothing there answers.
static bool PrintBlock(int line, uint32_t address, int count)
{
    bool answers = false;
    for (int i = 0; i < count; i++)
    {
        if (i % 4 == 0) PrintHex(2, line + i / 4, address + i * 4, 8);
        const uint8_t value = Read(address + i * 4);
        PrintHex(12 + i % 4 * 4, line + i / 4, value, 2);
        answers |= value != 0xff;
    }
    return answers;
}

int main()
{
    const uint8_t first = Read(ModemId); // before anything else, as the games do

    SRL::Core::Initialize(SRL::Types::HighColor::Colors::Black);
    SRL::Debug::Print(2, 2, "SATURN MODEM ID - VERSION 3");
    SRL::Debug::Print(2, 4, "ID AT 25885029 (GAMES WANT 11)");
    SRL::Debug::Print(2, 5, "AT START:");
    PrintHex(12, 5, first, 2);
    SRL::Debug::Print(2, 6, "NOW:");
    SRL::Debug::Print(2, 10, "MODEM NOT SWITCHED ON");
    SRL::Debug::Print(2, 24, "A: SWITCH THE MODEM ON   B: OFF");
    SRL::Debug::Print(2, 12, "NEXT TO THE ID, EVERY 4 BYTES");
    SRL::Debug::Print(2, 18, "SERIAL PORT, EVERY 4 BYTES");

    SRL::Input::Digital pad(0);
    for (uint32_t frame = 0;; frame++)
    {
        const bool on = pad.WasPressed(SRL::Input::Digital::Button::A);
        if (on || pad.WasPressed(SRL::Input::Digital::Button::B))
        {
            ConsoleCommand(on ? 0x0a : 0x0b);
            SRL::Debug::Print(2, 10, on ? "MODEM SWITCHED ON    " : "MODEM SWITCHED OFF   ");
        }
        if (frame % 60 == 0)
        {
            const uint8_t now = Read(ModemId);
            int same = 1;
            for (int i = 1; i < 100; i++) same += Read(ModemId) == now;

            PrintHex(12, 6, now, 2);
            SRL::Debug::Print(16, 6, same == 100 ? "SAME 100 TIMES   " : "CHANGES WHEN READ");
            PrintBlock(13, Registers, 16);
            const bool answers = PrintBlock(19, SerialPort, 8);
            if (same < 100)
                SRL::Debug::Print(2, 8, "RESULT: UNSTABLE, RESEAT AND RETRY  ");
            else if (now == 0x11)
                SRL::Debug::Print(2, 8, "RESULT: ANSWERS AS THE JAPANESE ONE ");
            else if (!answers)
                SRL::Debug::Print(2, 8, "RESULT: NO ANSWER FROM ANY MODEM    ");
            else
                SRL::Debug::Print(2, 8, "RESULT: NOT THE JAPANESE MODEM      ");
        }
        SRL::Core::Synchronize();
    }
}
