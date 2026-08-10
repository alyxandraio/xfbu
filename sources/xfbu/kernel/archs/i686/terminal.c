#include <xfbu/terminal.h>
#include <xfbu/panic.h>

#include <libkernel/serial.h>
#include <libkernel/hex.h>
#include <libkernel/heap.h>
#include <libkernel/util.h>
#include <libkernel/asm.h>

#include <libkernel/libc/stdint.h>
#include <libkernel/libc/stdbool.h>
#include <libkernel/libc/string.h>
#include <libkernel/libc/stdio.h>

extern uint8_t xfbu_start[];
extern uint8_t xfbu_end[];
extern void i686_regs_print(void);

static const char* find_char(const char* s, char c) {
    while (*s) {
        if (*s == c)
            return s;
        s++;
    }
    return (c == '\0') ? s : (const char*) 0;
}

static bool is_sensitive_memory(uint32_t addr, size_t size) {
    uint32_t end_addr = addr + (uint32_t) size;
    if (end_addr < addr)
        return true;

    if (addr < 0x1000)
        return true;

    uint32_t k_start = (uint32_t) &xfbu_start;
    uint32_t k_end = (uint32_t) &xfbu_end;
    if (addr < k_end && end_addr > k_start)
        return true;

    uint32_t h_start = (uint32_t) heap_ptr;
    uint32_t h_end = h_start + heap_size;
    if (addr < h_end && end_addr > h_start)
        return true;

    return false;
}

static bool parse_val(const char* str, uint32_t* out) {
    while (*str == ' ' || *str == '\t' || *str == '=' || *str == ':' || *str == '(' || *str == ',' || *str == ')')
        str++;
    if (*str == '\0')
        return false;

    uint32_t val = 0;
    int base = 10;
    size_t len = 0;
    const char* p = str;
    while (*p && *p != ' ' && *p != '\t' && *p != ',' && *p != ')' && *p != ']') {
        len++;
        p++;
    }
    if (len == 0)
        return false;

    if (len > 2 && str[0] == '0' && (str[1] == 'x' || str[1] == 'X')) {
        base = 16;
        str += 2;
        len -= 2;
    } else if (len > 2 && str[0] == '0' && (str[1] == 'b' || str[1] == 'B')) {
        base = 2;
        str += 2;
        len -= 2;
    } else if (len > 1 && (str[len - 1] == 'h' || str[len - 1] == 'H')) {
        base = 16;
        len -= 1;
    } else {
        for (size_t i = 0; i < len; i++) {
            if ((str[i] >= 'a' && str[i] <= 'f') || (str[i] >= 'A' && str[i] <= 'F')) {
                base = 16;
                break;
            }
        }
    }

    if (len == 0)
        return false;

    for (size_t i = 0; i < len; i++) {
        char c = str[i];
        int d = -1;
        if (c >= '0' && c <= '9')
            d = c - '0';
        else if (c >= 'a' && c <= 'f')
            d = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F')
            d = 10 + (c - 'A');
        else
            return false;

        if (d >= base)
            return false;
        val = val * base + d;
    }
    *out = val;
    return true;
}

static void handle_peek(const char* args) {
    char work[256];
    size_t arg_len = strlen(args);
    if (arg_len >= sizeof(work))
        arg_len = sizeof(work) - 1;
    memcpy(work, args, arg_len);
    work[arg_len] = '\0';

    for (size_t i = 0; i < arg_len; i++) {
        if (work[i] == '(' || work[i] == ')' || work[i] == ',' || work[i] == '=' || work[i] == ':' || work[i] == '\t' || work[i] == '[' || work[i] == ']')
            work[i] = ' ';
    }

    bool has_addr = false;
    uint32_t addr = 0;
    bool has_size = false;
    uint32_t size = 1;
    int expect_type = 0;

    char* token = work;
    while (*token) {
        while (*token == ' ')
            token++;
        if (*token == '\0')
            break;
        char* end = token;
        while (*end && *end != ' ')
            end++;
        if (*end) {
            *end = '\0';
            end++;
        }

        if (strcmp(token, "address") == 0 || strcmp(token, "addr") == 0 || strcmp(token, "a") == 0 || strcmp(token, "at") == 0 || strcmp(token, "from") == 0) {
            expect_type = 1;
        } else if (strcmp(token, "size") == 0 || strcmp(token, "len") == 0 || strcmp(token, "length") == 0 || strcmp(token, "bytes") == 0 || strcmp(token, "count") == 0 || strcmp(token, "for") == 0) {
            expect_type = 2;
        } else {
            uint32_t val = 0;
            if (parse_val(token, &val)) {
                if (expect_type == 1) {
                    addr = val;
                    has_addr = true;
                    expect_type = 0;
                } else if (expect_type == 2) {
                    size = val;
                    has_size = true;
                    expect_type = 0;
                } else {
                    if (!has_addr) {
                        addr = val;
                        has_addr = true;
                    } else if (!has_size) {
                        size = val;
                        has_size = true;
                    }
                }
            }
        }
        token = end;
    }

    if (!has_addr) {
        printf("error: peek requires an address argument. Example: peek(0x1000) or peek(address=0x1000, size=4)\r\n");
        return;
    }
    if (size == 0)
        size = 1;

    if (is_sensitive_memory(addr, size)) {
        printf("error: access to sensitive physical memory at 0x%X (size %u) is restricted\r\n", addr, size);
        return;
    }

    if (size == 1) {
        uint8_t b = *(volatile uint8_t*) (uintptr_t) addr;
        char b_str[3];
        byte_to_hex(b, b_str);
        printf("0x%X: 0x%s (%u) '%c'\r\n", addr, b_str, b, (b >= 32 && b <= 126) ? (char) b : '.');
    } else if (size == 2) {
        uint16_t w = *(volatile uint16_t*) (uintptr_t) addr;
        char w_str[5];
        short_to_hex(w, w_str);
        printf("0x%X: 0x%s (%u)\r\n", addr, w_str, w);
    } else if (size == 4) {
        uint32_t dw = *(volatile uint32_t*) (uintptr_t) addr;
        char dw_str[9];
        int_to_hex(dw, dw_str);
        printf("0x%X: 0x%s (%u)\r\n", addr, dw_str, dw);
    } else {
        for (size_t i = 0; i < size; i += 16) {
            char addr_str[9];
            int_to_hex(addr + i, addr_str);
            printf("0x%s: ", addr_str);
            for (size_t j = 0; j < 16; j++) {
                if (i + j < size) {
                    uint8_t b = *(volatile uint8_t*) (uintptr_t) (addr + i + j);
                    char b_str[3];
                    byte_to_hex(b, b_str);
                    printf("%s ", b_str);
                } else {
                    printf("   ");
                }
            }
            printf(" | ");
            for (size_t j = 0; j < 16; j++) {
                if (i + j < size) {
                    uint8_t b = *(volatile uint8_t*) (uintptr_t) (addr + i + j);
                    putchar((b >= 32 && b <= 126) ? (char) b : '.');
                }
            }
            printf("\r\n");
        }
    }
}

static void handle_poke(const char* args) {
    char work[256];
    size_t arg_len = strlen(args);
    if (arg_len >= sizeof(work))
        arg_len = sizeof(work) - 1;
    memcpy(work, args, arg_len);
    work[arg_len] = '\0';

    const char* q1 = find_char(args, '\"');
    if (!q1)
        q1 = find_char(args, '\'');
    if (q1) {
        char qchar = *q1;
        const char* q2 = find_char(q1 + 1, qchar);
        if (q2) {
            size_t slen = q2 - q1 - 1;
            char prefix[128];
            size_t plen = q1 - args;
            if (plen >= sizeof(prefix))
                plen = sizeof(prefix) - 1;
            memcpy(prefix, args, plen);
            prefix[plen] = '\0';

            uint32_t addr = 0;
            if (!parse_val(prefix, &addr)) {
                for (size_t i = 0; i < plen; i++) {
                    if (prefix[i] == '(' || prefix[i] == ',' || prefix[i] == '=' || prefix[i] == '\t')
                        prefix[i] = ' ';
                }
                char* tok = prefix;
                while (*tok) {
                    while (*tok == ' ') tok++;
                    if (!*tok) break;
                    char* end = tok;
                    while (*end && *end != ' ') end++;
                    if (*end) *end++ = '\0';
                    if (parse_val(tok, &addr)) break;
                    tok = end;
                }
            }

            if (addr == 0) {
                printf("error: poke string requires target physical address. Example: poke(0xB8000, \"hello\")\r\n");
                return;
            }

            if (is_sensitive_memory(addr, slen)) {
                printf("error: access to sensitive physical memory at 0x%X is restricted\r\n", addr);
                return;
            }

            for (size_t i = 0; i < slen; i++) {
                *(volatile uint8_t*) (uintptr_t) (addr + i) = (uint8_t) q1[1 + i];
            }
            printf("poked %u ASCII characters to physical address 0x%X\r\n", (uint32_t) slen, addr);
            return;
        }
    }

    for (size_t i = 0; i < arg_len; i++) {
        if (work[i] == '(' || work[i] == ')' || work[i] == ',' || work[i] == '=' || work[i] == ':' || work[i] == '\t' || work[i] == '[' || work[i] == ']')
            work[i] = ' ';
    }

    bool has_addr = false;
    uint32_t addr = 0;
    bool has_val = false;
    uint32_t val = 0;
    bool has_size = false;
    uint32_t size = 0;
    int expect_type = 0;

    char* token = work;
    while (*token) {
        while (*token == ' ')
            token++;
        if (*token == '\0')
            break;
        char* end = token;
        while (*end && *end != ' ')
            end++;
        if (*end) {
            *end = '\0';
            end++;
        }

        if (strcmp(token, "address") == 0 || strcmp(token, "addr") == 0 || strcmp(token, "a") == 0 || strcmp(token, "at") == 0 || strcmp(token, "to") == 0 || strcmp(token, "into") == 0 || strcmp(token, "target") == 0) {
            expect_type = 1;
        } else if (strcmp(token, "value") == 0 || strcmp(token, "val") == 0 || strcmp(token, "v") == 0 || strcmp(token, "data") == 0 || strcmp(token, "with") == 0 || strcmp(token, "content") == 0) {
            expect_type = 2;
        } else if (strcmp(token, "size") == 0 || strcmp(token, "len") == 0 || strcmp(token, "length") == 0 || strcmp(token, "bytes") == 0 || strcmp(token, "count") == 0) {
            expect_type = 3;
        } else {
            uint32_t num = 0;
            if (parse_val(token, &num)) {
                if (expect_type == 1) {
                    addr = num;
                    has_addr = true;
                    expect_type = 0;
                } else if (expect_type == 2) {
                    val = num;
                    has_val = true;
                    expect_type = 0;
                } else if (expect_type == 3) {
                    size = num;
                    has_size = true;
                    expect_type = 0;
                } else {
                    if (!has_addr) {
                        addr = num;
                        has_addr = true;
                    } else if (!has_val) {
                        val = num;
                        has_val = true;
                    } else if (!has_size) {
                        size = num;
                        has_size = true;
                    }
                }
            }
        }
        token = end;
    }

    if (!has_addr || !has_val) {
        printf("error: poke requires address and value arguments. Example: poke(0xB8000, 0x41) or poke(address=0x1000, value=0xFF, size=1)\r\n");
        return;
    }

    if (size == 0) {
        if (val > 0xFFFF)
            size = 4;
        else if (val > 0xFF)
            size = 2;
        else
            size = 1;
    }

    if (is_sensitive_memory(addr, size)) {
        printf("error: access to sensitive physical memory at 0x%X (size %u) is restricted\r\n", addr, size);
        return;
    }

    if (size == 1) {
        *(volatile uint8_t*) (uintptr_t) addr = (uint8_t) val;
    } else if (size == 2) {
        *(volatile uint16_t*) (uintptr_t) addr = (uint16_t) val;
    } else if (size == 4) {
        *(volatile uint32_t*) (uintptr_t) addr = (uint32_t) val;
    } else {
        for (size_t i = 0; i < size; i++) {
            *(volatile uint8_t*) (uintptr_t) (addr + i) = (uint8_t) (val >> ((i % 4) * 8));
        }
    }

    char v_str[9];
    int_to_hex(val, v_str);
    str_trim_leading_zeroes(v_str);
    printf("poked value 0x%s (%u byte%s) to physical address 0x%X\r\n", v_str, size, size == 1 ? "" : "s", addr);
}

static void trim_str(char* str) {
    char* start = str;
    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n')
        start++;
    if (start != str) {
        memmove(str, start, strlen(start) + 1);
    }
    size_t len = strlen(str);
    while (len > 0 && (str[len - 1] == ' ' || str[len - 1] == '\t' || str[len - 1] == '\r' || str[len - 1] == '\n')) {
        str[len - 1] = '\0';
        len--;
    }
}

static void execute_cmd(const char* cmd) {
    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "help()") == 0 || strncmp(cmd, "help(", 5) == 0 || strcmp(cmd, "?") == 0) {
        printf("Available commands (Pythonic natural language style):\r\n");
        printf("  peek(address, [size])          - Inspect physical memory (e.g. peek(0xB8000, 4))\r\n");
        printf("  poke(address, value, [size])   - Modify physical memory (e.g. poke(0xB8000, 0x41))\r\n");
        printf("  info()                         - Display kernel & system information\r\n");
        printf("  clear()                        - Clear terminal screen\r\n");
        printf("  panic([message])               - Trigger kernel panic routine\r\n");
        printf("  exit() / halt()                - Halt the kernel\r\n");
        return;
    }

    if (strcmp(cmd, "clear") == 0 || strcmp(cmd, "clear()") == 0 || strncmp(cmd, "clear(", 6) == 0) {
        printf("\x1b[2J\x1b[H");
        return;
    }

    if (strcmp(cmd, "info") == 0 || strcmp(cmd, "info()") == 0 || strncmp(cmd, "info(", 5) == 0) {
        i686_regs_print();
        return;
    }

    if (strcmp(cmd, "exit") == 0 || strcmp(cmd, "exit()") == 0 || strncmp(cmd, "exit(", 5) == 0 ||
        strcmp(cmd, "halt") == 0 || strcmp(cmd, "halt()") == 0 || strncmp(cmd, "halt(", 5) == 0 ||
        strcmp(cmd, "quit") == 0 || strcmp(cmd, "quit()") == 0 || strncmp(cmd, "quit(", 5) == 0) {
        printf("Halting XFBU kernel...\r\n");
        asm_cli();
        while (1)
            asm_hlt();
    }

    if (strncmp(cmd, "panic", 5) == 0 && (cmd[5] == '\0' || cmd[5] == '(' || cmd[5] == ' ')) {
        const char* msg = "user triggered panic from terminal";
        const char* q = find_char(cmd, '\"');
        if (!q) q = find_char(cmd, '\'');
        if (q) {
            static char pmsg[128];
            char qchar = *q;
            const char* q2 = find_char(q + 1, qchar);
            if (q2) {
                size_t len = q2 - q - 1;
                if (len >= sizeof(pmsg)) len = sizeof(pmsg) - 1;
                memcpy(pmsg, q + 1, len);
                pmsg[len] = '\0';
                msg = pmsg;
            }
        }
        panic(msg);
    }

    if (strncmp(cmd, "peek", 4) == 0 && (cmd[4] == '\0' || cmd[4] == '(' || cmd[4] == ' ')) {
        handle_peek(cmd + 4);
        return;
    }

    if (strncmp(cmd, "poke", 4) == 0 && (cmd[4] == '\0' || cmd[4] == '(' || cmd[4] == ' ')) {
        handle_poke(cmd + 4);
        return;
    }

    printf("Syntax error or unknown command: '%s'\r\nType help() for a list of available commands.\r\n", cmd);
}

void terminal_start(void) {
    printf("\r\n");

    char buffer[256];
    size_t buf_len = 0;

    while (1) {
        printf("> ");
        buf_len = 0;
        memset(buffer, 0, sizeof(buffer));

        while (1) {
            char c = 0;
            bool success = false;
            serial_rx(&c, &success);
            if (!success) {
                io_wait();
                continue;
            }

            if (c == '\n' && buf_len == 0) {
                continue;
            }

            if (c == '\r' || c == '\n') {
                printf("\r\n");
                buffer[buf_len] = '\0';
                break;
            } else if (c == '\b' || c == 0x7F) {
                if (buf_len > 0) {
                    buf_len--;
                    buffer[buf_len] = '\0';
                    printf("\b \b");
                }
            } else if (c >= 32 && c <= 126) {
                if (buf_len < sizeof(buffer) - 1) {
                    buffer[buf_len++] = c;
                    putchar(c);
                }
            }
        }

        trim_str(buffer);
        if (strlen(buffer) == 0)
            continue;

        execute_cmd(buffer);
    }
}
