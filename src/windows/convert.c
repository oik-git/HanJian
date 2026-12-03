#include "convert.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint16_t dictionary, width, first, count, bounds[257]; } Group;
typedef struct { uint16_t key, value; uint8_t value_len, key_len; } Record;
typedef struct { char magic[8]; uint32_t groups, records, units, reserved; } Header;
typedef struct {
    const Header *header;
    const Group *groups;
    const Record *records;
    const wchar_t *strings;
} Dictionary;

static const Header *open_dictionary(void) {
    HMODULE module = NULL;
    wchar_t path[32768];
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)(uintptr_t)&open_dictionary, &module)) return NULL;
    DWORD n = GetModuleFileNameW(module, path, 32768);
    if (!n || n >= 32768 - 12) return NULL;
    wchar_t *separator = wcsrchr(path, L'\\');
    if (!separator) return NULL;
    wcscpy(separator + 1, L"HanJian.dat");
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER bytes;
    HANDLE mapping = NULL;
    if (GetFileSizeEx(file,&bytes) && bytes.QuadPart >= (LONGLONG)sizeof(Header) &&
        bytes.QuadPart <= 1024 * 1024)
        mapping = CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL);
    CloseHandle(file);
    if (!mapping) return NULL;
    const Header *h = (const Header *)MapViewOfFile(mapping,FILE_MAP_READ,0,0,0);
    CloseHandle(mapping);
    if (!h) return NULL;
    uint64_t expected = sizeof(*h) + (uint64_t)h->groups * sizeof(Group) +
                        (uint64_t)h->records * sizeof(Record) + (uint64_t)h->units * sizeof(wchar_t);
    if (memcmp(h->magic,"HJDICT01",8) || h->groups>128 || h->records>=UINT16_MAX-1 ||
        h->units>=UINT16_MAX || expected!=(uint64_t)bytes.QuadPart) {
        UnmapViewOfFile(h);
        return NULL;
    }
    return h;
}

static BOOL read_tables(Dictionary *d, const Header *header) {
    d->header = header;
    d->groups = (const Group *)(header + 1);
    d->records = (const Record *)(d->groups + header->groups);
    d->strings = (const wchar_t *)(d->records + header->records);
    uint32_t next = 0;
    for (uint32_t i=0; i<header->groups; ++i) {
        const Group *g=&d->groups[i];
        if (g->dictionary>4 || !g->width || g->width>255 || g->first!=next ||
            g->bounds[0]!=next) return FALSE;
        next += g->count;
        if (next>header->records || g->bounds[256]!=next) return FALSE;
        for (unsigned j=0; j<256; ++j)
            if (g->bounds[j]>g->bounds[j+1]) return FALSE;
        for (unsigned j=g->first; j<next; ++j) {
            const Record *r=&d->records[j];
            if (r->key_len!=g->width || !r->value_len ||
                (unsigned)r->key+r->key_len>header->units ||
                (unsigned)r->value+r->value_len>header->units) return FALSE;
        }
    }
    return next==header->records;
}

static uint16_t find_key(const Dictionary *d, const Group *g, const wchar_t *text) {
    unsigned page=(unsigned)text[0]>>8;
    unsigned left=g->bounds[page], right=g->bounds[page+1];
    while (left<right) {
        unsigned middle=left+(right-left)/2;
        int order=wmemcmp(text,d->strings+d->records[middle].key,g->width);
        if (order==0) return (uint16_t)(middle+1);
        if (order<0) right=middle;
        else left=middle+1;
    }
    return 0;
}

static wchar_t *convert_stage(const Dictionary *d, const wchar_t *text, unsigned first, unsigned last) {
    size_t n=wcslen(text), output_len=n;
    uint16_t *marks=n ? (uint16_t *)calloc(n,sizeof(*marks)) : NULL;
    if (n && !marks) return NULL;
    /* Within each dictionary OpenCC takes the longest matches anywhere in the
       remaining spans, breaking ties left to right. Processing widths in that
       order gives the same parse without quadratic substring copies. */
    for (uint32_t k=0; k<d->header->groups; ++k) {
        const Group *g=&d->groups[k];
        if (g->dictionary<first || g->dictionary>last || g->width>n) continue;
        for (size_t i=0; i<=n-g->width; ++i) {
            if (marks[i]) continue;
            uint16_t id=find_key(d,g,text+i);
            if (!id) continue;
            unsigned j=1;
            while (j<g->width && !marks[i+j]) ++j;
            if (j!=g->width) continue;
            marks[i]=id;
            for (j=1; j<g->width; ++j) marks[i+j]=UINT16_MAX;
            unsigned value_len=d->records[id-1].value_len;
            if (output_len-g->width>SIZE_MAX-value_len) { free(marks); return NULL; }
            output_len=output_len-g->width+value_len;
            i+=g->width-1;
        }
    }
    if (output_len>=SIZE_MAX/sizeof(wchar_t)) { free(marks); return NULL; }
    wchar_t *out=(wchar_t *)malloc((output_len+1)*sizeof(wchar_t));
    if (out) {
        size_t written=0;
        for (size_t i=0; i<n;) {
            if (!marks[i]) { out[written++]=text[i++]; continue; }
            const Record *r=&d->records[marks[i]-1];
            memcpy(out+written,d->strings+r->value,r->value_len*sizeof(wchar_t));
            written+=r->value_len;
            i+=r->key_len;
        }
        out[written]=0;
    }
    free(marks);
    return out;
}

wchar_t *convert_text(const wchar_t *text, BOOL phrases) {
    if (!text) return NULL;
    const Header *header=open_dictionary();
    if (!header) return NULL;
    Dictionary d;
    wchar_t *out=NULL;
    if (read_tables(&d,header)) {
        wchar_t *regional=phrases ? convert_stage(&d,text,0,2) : NULL;
        if (!phrases || regional)
            out=convert_stage(&d,phrases ? regional : text,3,4);
        free(regional);
    }
    UnmapViewOfFile(header);
    return out;
}

void converter_reset(void) {
    /* The mapping and conversion buffers are released before convert_text returns. */
}
