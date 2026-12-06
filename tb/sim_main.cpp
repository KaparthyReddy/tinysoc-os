// tb/sim_main.cpp : Verilator harness for the tinysoc SoC, built for tinysoc-os.
//
// Plusargs:
//   +BOOTROM_INIT=<hex>  +SRAM_INIT=<hex>   memory images (handled by the RTL)
//   +boot_mode=<0..3>    0 UART load, 1 jump to SRAM (default 1), 2 self-test
//   +uart_load=<bin>     with boot_mode 0: send LEN,DATA,CRC32 to the boot ROM
//   +exp=<script>        expect/send script (see below)
//   +max_cycles=<n>      timeout (default 60000000)
//   +uart_bit=<cycles>   clocks per UART bit (default 16 = 1.8432 MHz / 115200)
//   +uart_gap=<cycles>   idle clocks after each typed character (default 3000)
//   +uart_start=<cycles> delay before an UART load starts (default 20000)
//   +exp_timeout=<n>     clocks an "expect" waits before the run fails (default 30000000)
//   +vcd=<file>  +trace=<file>   waveform, CPU retire trace
// The SoC's UART output is decoded from the uart_txd pin and shown on stdout.
//
// Script lines (escapes \n \r \t \b \\ work in the text):
//   expect <text>      wait until <text> appears on the console after the previous match
//   send <text>        type <text> into the UART
//   wait <cycles>      do nothing for a while
//   # comment
// Prints one line at the end: [TB] RESULT=PASS|FAIL|TIMEOUT ...   Exit code 0 pass, 1 fail, 2 timeout, 3 usage.
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "Vsoc_top.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

namespace {

std::string plus_str(VerilatedContext* ctx, const char* key, const std::string& def = "")
{
    const char* m = ctx->commandArgsPlusMatch(key);
    if (!m || !m[0]) return def;
    const char* eq = std::strchr(m, '=');
    return eq ? std::string(eq + 1) : std::string();
}

uint64_t plus_u64(VerilatedContext* ctx, const char* key, uint64_t def)
{
    std::string s = plus_str(ctx, key);
    return s.empty() ? def : std::strtoull(s.c_str(), nullptr, 0);
}

std::vector<uint8_t> read_file(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        std::fprintf(stderr, "[TB] cannot open %s\n", path.c_str());
        std::exit(3);
    }
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

uint32_t crc32_ieee(const std::vector<uint8_t>& d)
{
    uint32_t c = 0xFFFFFFFFu;
    for (uint8_t b : d) {
        c ^= b;
        for (int i = 0; i < 8; i++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

std::string unescape(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            switch (s[++i]) {
            case 'n':  o += '\n'; break;
            case 'r':  o += '\r'; break;
            case 't':  o += '\t'; break;
            case 'b':  o += '\b'; break;
            case '\\': o += '\\'; break;
            default:   o += '\\'; o += s[i]; break;
            }
        } else {
            o += s[i];
        }
    }
    return o;
}

// ---------------------------------------------------------------------------------------
// 8N1 serial transmitter driving the SoC's uart_rxd; bytes carry their own trailing gap.
class UartRx {
public:
    void configure(uint32_t bit_cycles) { bit_ = bit_cycles; }
    void hold(uint32_t cycles) { gapcnt_ = cycles; }
    void push(uint8_t b, uint32_t gap) { q_.push_back({b, gap}); }
    void push(const std::string& s, uint32_t gap) { for (unsigned char c : s) push(c, gap); }
    bool busy() const { return st_ != GAP || !q_.empty(); }

    uint8_t out() const
    {
        switch (st_) {
        case START: return 0;
        case DATA:  return (cur_ >> bi_) & 1u;
        default:    return 1;
        }
    }

    void advance()   // once per clock, after the clock edge
    {
        switch (st_) {
        case GAP:
            if (!q_.empty()) {
                if (gapcnt_) { gapcnt_--; }
                else { cur_ = q_.front().b; gap_after_ = q_.front().gap; q_.pop_front(); st_ = START; cnt_ = bit_; }
            }
            break;
        case START:
            if (--cnt_ == 0) { st_ = DATA; bi_ = 0; cnt_ = bit_; }
            break;
        case DATA:
            if (--cnt_ == 0) {
                cnt_ = bit_;
                if (++bi_ == 8) st_ = STOP;
            }
            break;
        case STOP:
            if (--cnt_ == 0) { st_ = GAP; gapcnt_ = gap_after_; }
            break;
        }
    }

private:
    struct QB { uint8_t b; uint32_t gap; };
    enum State { GAP, START, DATA, STOP };
    State st_ = GAP;
    std::deque<QB> q_;
    uint32_t bit_ = 16, gapcnt_ = 0, gap_after_ = 0, cnt_ = 0;
    unsigned bi_ = 0;
    uint8_t cur_ = 0;
};

// 8N1 receiver decoding the SoC's uart_txd (samples in the middle of every bit).
class UartTx {
public:
    void configure(uint32_t bit_cycles) { bit_ = bit_cycles; }

    bool sample(uint8_t line, uint8_t& c)   // once per clock; true when a byte is complete
    {
        switch (st_) {
        case IDLE:
            if (!line) { st_ = START; cnt_ = bit_ / 2 ? bit_ / 2 : 1; }
            break;
        case START:
            if (--cnt_ == 0) {
                if (line) st_ = IDLE;                       // glitch
                else { st_ = DATA; bi_ = 0; cnt_ = bit_; acc_ = 0; }
            }
            break;
        case DATA:
            if (--cnt_ == 0) {
                acc_ |= (line ? 1u : 0u) << bi_;
                cnt_ = bit_;
                if (++bi_ == 8) st_ = STOP;
            }
            break;
        case STOP:
            if (--cnt_ == 0) { st_ = IDLE; c = acc_; return true; }
            break;
        }
        return false;
    }

private:
    enum State { IDLE, START, DATA, STOP };
    State st_ = IDLE;
    uint32_t bit_ = 16, cnt_ = 0;
    unsigned bi_ = 0;
    uint8_t acc_ = 0;
};

// ---------------------------------------------------------------------------------------
struct Step {
    enum Kind { EXPECT, SEND, WAIT } kind;
    std::string text;
    uint64_t n = 0;
};

struct Script {
    std::vector<Step> steps;
    size_t idx = 0, match_pos = 0;
    uint64_t deadline = 0, wait_until = 0;
    bool armed = false, failed = false;
    std::string fail_msg;
};

std::vector<Step> parse_script(const std::string& path)
{
    std::ifstream f(path);
    if (!f) {
        std::fprintf(stderr, "[TB] cannot open script %s\n", path.c_str());
        std::exit(3);
    }
    std::vector<Step> steps;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        size_t sp = line.find(' ');
        std::string kw = line.substr(0, sp);
        std::string rest = (sp == std::string::npos) ? "" : line.substr(sp + 1);
        Step s;
        if (kw == "expect")      { s.kind = Step::EXPECT; s.text = unescape(rest); }
        else if (kw == "send")   { s.kind = Step::SEND;   s.text = unescape(rest); }
        else if (kw == "wait")   { s.kind = Step::WAIT;   s.n = std::strtoull(rest.c_str(), nullptr, 0); }
        else { std::fprintf(stderr, "[TB] bad script line: %s\n", line.c_str()); std::exit(3); }
        steps.push_back(s);
    }
    return steps;
}

void script_poll(Script& sc, const std::string& con, bool& dirty, uint64_t cycles, UartRx& rx,
                 uint32_t send_gap, uint64_t step_timeout)
{
    while (!sc.failed && sc.idx < sc.steps.size()) {
        Step& s = sc.steps[sc.idx];
        if (s.kind == Step::SEND) {
            rx.push(s.text, send_gap);
            sc.idx++; sc.armed = false;
            continue;
        }
        if (s.kind == Step::WAIT) {
            if (!sc.armed) { sc.wait_until = cycles + s.n; sc.armed = true; }
            if (cycles >= sc.wait_until) { sc.idx++; sc.armed = false; continue; }
            return;
        }
        // EXPECT
        if (!sc.armed) { sc.deadline = cycles + step_timeout; sc.armed = true; dirty = true; }
        if (dirty) {
            size_t pos = con.find(s.text, sc.match_pos);
            if (pos != std::string::npos) {
                sc.match_pos = pos + s.text.size();
                sc.idx++; sc.armed = false;
                continue;
            }
            dirty = false;
        }
        if (cycles > sc.deadline) {
            sc.failed = true;
            sc.fail_msg = "expect timeout waiting for: " + s.text;
        }
        return;
    }
}

}  // namespace

int main(int argc, char** argv)
{
    const std::unique_ptr<VerilatedContext> ctx{new VerilatedContext};
    ctx->commandArgs(argc, argv);
    ctx->traceEverOn(true);

    if (plus_str(ctx.get(), "BOOTROM_INIT").empty()) {
        std::fprintf(stderr, "[TB] usage: Vsoc_top +BOOTROM_INIT=bootrom.hex +SRAM_INIT=img.hex +boot_mode=1 "
                             "[+exp=script] [+max_cycles=N] [+vcd=f]\n");
        return 3;
    }

    const uint64_t max_cycles = plus_u64(ctx.get(), "max_cycles", 60000000);
    const unsigned boot_mode  = static_cast<unsigned>(plus_u64(ctx.get(), "boot_mode", 1)) & 3u;
    const uint32_t bit_cycles = static_cast<uint32_t>(plus_u64(ctx.get(), "uart_bit", 16));
    const uint32_t send_gap   = static_cast<uint32_t>(plus_u64(ctx.get(), "uart_gap", 3000));
    const uint32_t start_dly  = static_cast<uint32_t>(plus_u64(ctx.get(), "uart_start", 20000));
    const uint64_t exp_tmo    = plus_u64(ctx.get(), "exp_timeout", 30000000);
    const std::string vcd_path    = plus_str(ctx.get(), "vcd");
    const std::string trace_path  = plus_str(ctx.get(), "trace");
    const std::string load_path   = plus_str(ctx.get(), "uart_load");
    const std::string script_path = plus_str(ctx.get(), "exp");

    UartRx rx;
    UartTx tx;
    rx.configure(bit_cycles);
    tx.configure(bit_cycles);

    if (!load_path.empty()) {
        std::vector<uint8_t> img = read_file(load_path);
        auto put32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) rx.push(static_cast<uint8_t>(v >> (8 * i)), 400); };
        rx.hold(start_dly);
        put32(static_cast<uint32_t>(img.size()));
        for (uint8_t b : img) rx.push(b, 400);
        put32(crc32_ieee(img));
    }

    Script sc;
    if (!script_path.empty()) sc.steps = parse_script(script_path);

    const std::unique_ptr<Vsoc_top> top{new Vsoc_top{ctx.get()}};

    std::unique_ptr<VerilatedVcdC> tfp;
    if (!vcd_path.empty()) {
        tfp.reset(new VerilatedVcdC);
        top->trace(tfp.get(), 99);
        tfp->open(vcd_path.c_str());
    }
    FILE* tracef = trace_path.empty() ? nullptr : std::fopen(trace_path.c_str(), "w");

    auto half = [&](uint8_t clk) {
        top->clk = clk;
        top->eval();
        if (tfp) tfp->dump(ctx->time());
        ctx->timeInc(1);
    };

    top->clk = 0;
    top->rst_n = 0;
    top->uart_rxd = 1;
    top->boot_mode = boot_mode;
    for (int i = 0; i < 8; i++) { half(0); half(1); }
    top->rst_n = 1;

    std::string con;
    bool dirty = false, finished = false;
    uint64_t cycles = 0, instret = 0;
    unsigned extra = 0;

    while (!ctx->gotFinish() && cycles < max_cycles) {
        top->uart_rxd = rx.out();
        half(0);
        if (top->trace_valid) {
            instret++;
            if (tracef) std::fprintf(tracef, "%08x %08x\n", top->trace_pc, top->trace_insn);
        }
        half(1);
        rx.advance();
        cycles++;

        uint8_t c;
        if (tx.sample(top->uart_txd, c)) {
            con.push_back(static_cast<char>(c));
            std::fputc(c, stdout);
            if (c == '\n') std::fflush(stdout);
            dirty = true;
        }
        if (top->test_valid) finished = true;

        script_poll(sc, con, dirty, cycles, rx, send_gap, exp_tmo);
        if (sc.failed) break;
        if (finished && ++extra > 20) break;
    }

    const uint32_t value = top->test_value;
    top->final();
    if (tfp) tfp->close();
    if (tracef) std::fclose(tracef);
    std::fflush(stdout);

    const double cpi = instret ? static_cast<double>(cycles) / static_cast<double>(instret) : 0.0;

    if (sc.failed) {
        std::printf("\n[TB] RESULT=FAIL %s (cycles=%" PRIu64 ")\n", sc.fail_msg.c_str(), cycles);
        return 1;
    }
    if (!finished) {
        std::printf("\n[TB] RESULT=TIMEOUT cycles=%" PRIu64 " instret=%" PRIu64 "\n", cycles, instret);
        return 2;
    }
    if (sc.idx < sc.steps.size()) {
        std::printf("\n[TB] RESULT=FAIL script incomplete: %zu of %zu steps done\n", sc.idx, sc.steps.size());
        return 1;
    }
    if (value == 1) {
        std::printf("\n[TB] RESULT=PASS cycles=%" PRIu64 " instret=%" PRIu64 " cpi=%.2f\n", cycles, instret, cpi);
        return 0;
    }
    std::printf("\n[TB] RESULT=FAIL code=%u cycles=%" PRIu64 " instret=%" PRIu64 "\n", value >> 1, cycles, instret);
    return 1;
}
