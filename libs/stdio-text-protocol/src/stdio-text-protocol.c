#include "stdio-text-protocol/stdio-text-protocol.h"
#include "pico/stdlib.h"
#include "logging/log.h"




static char line[STDIO_TEXT_PROTOCOL_LINE_SIZE];
static int line_length;
command_t request;

static char quoted_line[STDIO_TEXT_PROTOCOL_QUOTED_LINE_SIZE];
static size_t quoted_length;
static bool quoted_overflow;
static bool quoted_skip_lf;

static bool parse_quoted(command_t *command)
{
    char *read = quoted_line;
    char *write = quoted_line;
    bool name = true;
    while (*read)
    {
        while (*read == ' ') ++read;
        if (!*read) break;
        if (name)
            command->name = write;
        else
        {
            if (command->argc == STDIO_TEXT_PROTOCOL_QUOTED_MAX_ARGS)
                return false;
            command->argv[command->argc++] = write;
        }

        if (*read == '"')
        {
            if (name) return false;
            ++read;
            while (*read && *read != '"')
            {
                if (*read == '\\')
                {
                    ++read;
                    if (*read != '"' && *read != '\\') return false;
                }
                *write++ = *read++;
            }
            if (*read != '"') return false;
            ++read;
            if (*read && *read != ' ') return false;
        }
        else
        {
            while (*read && *read != ' ')
            {
                if (*read == '"') return false;
                *write++ = *read++;
            }
        }
        while (*read == ' ') ++read;
        *write++ = '\0';
        name = false;
    }
    return true;
}

const command_t *stdio_text_protocol_handle_quoted(bool *invalid_quotes)
{
    if (invalid_quotes) *invalid_quotes = false;
    int symbol = getchar_timeout_us(0);
    if (symbol == PICO_ERROR_TIMEOUT) return NULL;
    if (quoted_skip_lf)
    {
        quoted_skip_lf = false;
        if (symbol == '\n') return NULL;
    }
    if (symbol == '\r' || symbol == '\n')
    {
        quoted_skip_lf = symbol == '\r';
        putchar('\n');
        quoted_line[quoted_length] = '\0';
        request = (command_t){0};
        request.truncated = quoted_overflow;
        bool valid = quoted_overflow || parse_quoted(&request);
        quoted_length = 0;
        quoted_overflow = false;
        if (!valid)
        {
            if (invalid_quotes) *invalid_quotes = true;
            return NULL;
        }
        return request.name || request.truncated ? &request : NULL;
    }
    if (symbol == 0x08 || symbol == 0x7f)
    {
        if (quoted_length && !quoted_overflow)
        {
            --quoted_length;
            printf("\b \b");
        }
    }
    else if (symbol >= ' ' && symbol <= '~')
    {
        putchar(symbol);
        if (quoted_length + 1 < sizeof quoted_line && !quoted_overflow)
            quoted_line[quoted_length++] = (char)symbol;
        else
            quoted_overflow = true;
    }
    return NULL;
}


void stdio_text_protocol_init(void){
    line_length = 0;
    quoted_length = 0;
    quoted_overflow = false;
    quoted_skip_lf = false;
}


static const command_t *handle_legacy(bool with_tail)
{
    // читаем символ без ожидания; нет символа — возвращаем NULL
    int symbol = getchar_timeout_us(0);

    if (symbol == PICO_ERROR_TIMEOUT)
    {
        return NULL;
    }

    
    // строка получена. делим её на имя, аргументы и возращаем.
    if (symbol == '\r' || symbol == '\n')
    {
        putchar('\n');
        line[line_length] = '\0';

        request = (command_t){0};

        if (line_length > 0)
        {
            LOG_DBG("got %s\n", line);
            char *p = line;
            while (*p == ' ' || *p == '\r') p++; // пропускаем пробелы в начале
            request.name = p;
            while (*p && *p != ' ') p++;
                if (*p == ' ') { *p = '\0'; p++; }

                // остальные аргументы
                while (*p) {
                    // пропускаем повторные пробелы
                    while (*p == ' ') p++;
                    if (!*p) break;

                    if (request.argc >= STDIO_TEXT_PROTOCOL_MAX_ARGS) {
                        if (with_tail) {
                            request.tail = p;
                            break;
                        }
                        request.truncated = true;
                        break;
                    }

                    request.argv[request.argc++] = p;
                    while (*p && *p != ' ') p++;
                    if (*p == ' ') { *p = '\0'; p++; }
                }
            line_length = 0;
            return &request;

            }

        }


    // Backspace (0x08 или 0x7f): убираем последний символ и стираем его на экране "\b \b"
    // печатный символ: кладём в буфер и повторяем в терминал;
    // буфер полон — помечаем строку как переполненную
    if (line_length + 1 < STDIO_TEXT_PROTOCOL_LINE_SIZE)
    {

        if (symbol == 0x08 || symbol == 0x7f) {
            if (line_length != 0){
                line_length = line_length -1;
                putchar(0x08);
                putchar(0x20);
                putchar(0x08);
            }
        } else if (symbol > 0x08 && symbol <= 0x7e){
            if (line_length <=63){
                line[line_length] = (char)symbol;
                line_length = line_length + 1;
                putchar(symbol);
            } else  if (line_length >63){
                
                request.truncated = true;
            }
        }

    }

    return NULL;
}

const command_t *stdio_text_protocol_handle(void)
{
    return handle_legacy(false);
}

const command_t *stdio_text_protocol_handle_with_tail(void)
{
    return handle_legacy(true);
}


