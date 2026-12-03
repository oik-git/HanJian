#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "engine.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

/* The shipped HJDICT01 file and both supported Mac architectures are little-endian. */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "HJDICT01 requires a little-endian target"
#endif
typedef struct { uint16_t dictionary, width, first, count, bounds[257]; } Group;
typedef struct { uint16_t key, value; uint8_t value_len, key_len; } Record;
typedef struct { char magic[8]; uint32_t groups, records, units, reserved; } Header;
_Static_assert(sizeof(Group)==522 && sizeof(Record)==6 && sizeof(Header)==24,
               "HJDICT01 on-disk record alignment changed");
typedef struct {
    const Header *header;
    const Group *groups;
    const Record *records;
    const uint16_t *strings;
} Dictionary;

typedef struct { const void *address; size_t length; } Mapping;
enum { MAX_BYTES = 1024 * 1024 };

static bool map_dictionary(const char *path, Mapping *map) {
#ifdef _WIN32
    /* Windows is used by the cross-platform validation harness. Accept the
       same UTF-8 paths as the Mac API, including paths containing Han text. */
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,NULL,0);
    if (n<=0 || n>32768) return false;
    wchar_t *wide=malloc((size_t)n*sizeof(*wide));
    if (!wide) return false;
    int written=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,wide,n);
    HANDLE file=written==n ? CreateFileW(wide,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
                                         NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL) : INVALID_HANDLE_VALUE;
    free(wide);
    if (file==INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    HANDLE mapping=NULL;
    if (GetFileSizeEx(file,&size) && size.QuadPart>=(LONGLONG)sizeof(Header) && size.QuadPart<=MAX_BYTES)
        mapping=CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL);
    CloseHandle(file);
    if (!mapping) return false;
    map->address=MapViewOfFile(mapping,FILE_MAP_READ,0,0,0);
    CloseHandle(mapping);
    map->length=(size_t)size.QuadPart;
    return map->address!=NULL;
#else
    int fd=open(path,O_RDONLY | O_CLOEXEC);
    if (fd<0) return false;
    struct stat st;
    void *p=MAP_FAILED;
    if (fstat(fd,&st)==0 && S_ISREG(st.st_mode) &&
        st.st_size>=(off_t)sizeof(Header) && st.st_size<=MAX_BYTES) {
        map->length=(size_t)st.st_size;
        p=mmap(NULL,map->length,PROT_READ,MAP_PRIVATE,fd,0);
    }
    close(fd);
    if (p==MAP_FAILED) return false;
    map->address=p;
    return true;
#endif
}

static void unmap_dictionary(Mapping *map) {
#ifdef _WIN32
    UnmapViewOfFile(map->address);
#else
    munmap((void *)map->address,map->length);
#endif
}

static bool read_tables(Dictionary *d, const Mapping *map) {
    const Header *h=map->address;
    uint64_t bytes=sizeof(*h)+(uint64_t)h->groups*sizeof(Group)+
                   (uint64_t)h->records*sizeof(Record)+(uint64_t)h->units*sizeof(uint16_t);
    if (memcmp(h->magic,"HJDICT01",8) || h->reserved || !h->groups || h->groups>128 ||
        !h->records || h->records>=UINT16_MAX-1 || !h->units || h->units>=UINT16_MAX ||
        bytes!=map->length) return false;
    d->header=h;
    d->groups=(const Group *)(h+1);
    d->records=(const Record *)(d->groups+h->groups);
    d->strings=(const uint16_t *)(d->records+h->records);
    uint32_t next=0;
    for (uint32_t i=0;i<h->groups;++i) {
        const Group *g=&d->groups[i];
        if (g->dictionary>4 || !g->width || g->width>UINT8_MAX || g->first!=next ||
            g->bounds[0]!=next) return false;
        next+=g->count;
        if (next>h->records || g->bounds[256]!=next) return false;
        for (unsigned p=0;p<256;++p)
            if (g->bounds[p]>g->bounds[p+1]) return false;
        for (unsigned r=g->first;r<next;++r) {
            const Record *entry=&d->records[r];
            if (entry->key_len!=g->width || !entry->value_len ||
                (unsigned)entry->key+entry->key_len>h->units ||
                (unsigned)entry->value+entry->value_len>h->units) return false;
        }
    }
    return next==h->records;
}

static int compare_units(const uint16_t *a, const uint16_t *b, size_t width) {
    for (size_t i=0;i<width;++i)
        if (a[i]!=b[i]) return (int)a[i]-(int)b[i];
    return 0;
}

static uint16_t find_key(const Dictionary *d, const Group *g, const uint16_t *s) {
    unsigned page=(unsigned)s[0]>>8;
    unsigned lo=g->bounds[page],hi=g->bounds[page+1];
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        int order=compare_units(s,d->strings+d->records[mid].key,g->width);
        if (!order) return (uint16_t)(mid+1);
        if (order<0) hi=mid;
        else lo=mid+1;
    }
    return 0;
}

static uint16_t *convert_stage(const Dictionary *d, const uint16_t *s, unsigned first, unsigned last) {
    size_t n=0;
    while (s[n]) ++n;
    size_t length=n;
    uint16_t *marks=n ? calloc(n,sizeof(*marks)) : NULL;
    if (n && !marks) return NULL;
    /* The generator orders groups by dictionary precedence, then by descending
       Unicode-key length. Break ties left-to-right, skipping occupied ranges.
       This matches OpenCC's longest match anywhere within each remaining span. */
    for (uint32_t k=0;k<d->header->groups;++k) {
        const Group *g=&d->groups[k];
        if (g->dictionary<first || g->dictionary>last || g->width>n) continue;
        for (size_t i=0;i<=n-g->width;++i) {
            if (marks[i]) continue;
            uint16_t id=find_key(d,g,s+i);
            if (!id) continue;
            unsigned j=1;
            while (j<g->width && !marks[i+j]) ++j;
            if (j!=g->width) continue;
            marks[i]=id;
            for (j=1;j<g->width;++j) marks[i+j]=UINT16_MAX;
            unsigned val=d->records[id-1].value_len;
            if (length-g->width>SIZE_MAX-val) { free(marks); return NULL; }
            length=length-g->width+val;
            i+=g->width-1;
        }
    }
    if (length>=SIZE_MAX/sizeof(uint16_t)) { free(marks); return NULL; }
    uint16_t *out=malloc((length+1)*sizeof(*out));
    if (out) {
        size_t written=0;
        for (size_t i=0;i<n;) {
            if (!marks[i]) { out[written++]=s[i++]; continue; }
            const Record *r=&d->records[marks[i]-1];
            memcpy(out+written,d->strings+r->value,r->value_len*sizeof(*out));
            written+=r->value_len;
            i+=r->key_len;
        }
        out[written]=0;
    }
    free(marks);
    return out;
}

uint16_t *hj_convert(const uint16_t *text, int phrases, const char *dictionary_path) {
    if (!text || !dictionary_path || !*dictionary_path) return NULL;
    Mapping map={0};
    if (!map_dictionary(dictionary_path,&map)) return NULL;
    Dictionary d;
    uint16_t *out=NULL;
    if (read_tables(&d,&map)) {
        uint16_t *regional=phrases ? convert_stage(&d,text,0,2) : NULL;
        if (!phrases || regional) out=convert_stage(&d,phrases ? regional : text,3,4);
        free(regional);
    }
    unmap_dictionary(&map);
    return out;
}
