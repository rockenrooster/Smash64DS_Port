#ifndef NDS_FILE_TOKEN_H
#define NDS_FILE_TOKEN_H

/* A clip's file token: the address of its &ll...FileID symbol, which no memory
 * is behind and which holds the asset's number (src/port/reloc_file_tokens.c).
 * Whole words apart, as the addresses of variables are. */
#define NDS_FILE_TOKEN_BASE 0x0f000000u
#define NDS_FILE_TOKEN(number_) (NDS_FILE_TOKEN_BASE + ((number_) << 2))
#define NDS_FILE_TOKEN_HOLDS(token_) \
    (((token_) & 0xfffc0003u) == NDS_FILE_TOKEN_BASE)
#define NDS_FILE_TOKEN_NUMBER(token_) (((token_) >> 2) & 0xffffu)

#endif /* NDS_FILE_TOKEN_H */
