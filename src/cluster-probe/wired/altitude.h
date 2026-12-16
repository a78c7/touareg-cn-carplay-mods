/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
/* Passive GGA trial. No coordinates or full sentences leave the caller. */
#ifndef ALT_STATE
#define ALT_STATE "/tmp/vwcn_gga_alt.state"
#endif
#define ALT_BAD (-999)
#define ALT_SKIP (-1000)
/* Same 16-byte RAM record as trial. 0001 stays 'old/unspecified'.
 * Reserve 0002..0013 for rejection reasons, all outside the height domain. */
enum { ALT_FORMAT=-998, ALT_SUM, ALT_UNIT, ALT_TIME, ALT_COORD, ALT_QUALITY,
       ALT_ESTIMATED, ALT_SATS, ALT_HDOP, ALT_HEIGHT, ALT_PACKET, ALT_MULTI };
static int alt_hex(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 32;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}
/* Decimal to tenths, no locale, no exponent. */
static int alt_number(const char *s, int sign, int *value) {
    int minus = sign && *s == '-', n = 0;
    s += minus;
    if (*s < '0' || *s > '9') return 0;
    while (*s >= '0' && *s <= '9') {
        if (n > 99999) return 0;
        n = n * 10 + *s++ - '0';
    }
    n *= 10;
    if (*s == '.') {
        s++;
        if (*s < '0' || *s > '9') return 0;
        n += *s - '0';
        while (*s >= '0' && *s <= '9') s++;
    }
    *value = minus ? -n : n;
    return !*s;
}
static int alt_coord(const char *s, int digits, int limit) {
    int v=0;
    for (int j=0;j<digits;j++) {
        if (s[j]<'0' || s[j]>'9') return 0;
        v=v*10+s[j]-'0';
    }
    if (v>limit || v%100>=60 || s[digits]!='.' || !s[digits+1]) return 0;
    for (s+=digits+1;*s;s++)
        if (*s<'0' || *s>'9' || (v==limit && *s!='0')) return 0;
    return 1;
}
static int alt_sentence(const uint8_t *s, size_t n, int *utc) {
    if (n < 7 || (memcmp(s,"$GPGGA,",7) && memcmp(s,"$GNGGA,",7))) return ALT_SKIP;
    while (n && (!s[n-1] || s[n-1]=='\r' || s[n-1]=='\n')) n--;
    if (n < 20 || n > 96 || s[n-3] != '*') return ALT_FORMAT;
    int h=alt_hex(s[n-2]), l=alt_hex(s[n-1]), sum=0;
    if (h<0 || l<0) return ALT_FORMAT;
    char buf[97], *f[16];
    int nf=1;
    f[0]=buf+1;
    for (size_t k=1; k<n-3; ++k) {
        if (s[k]<32 || s[k]>126 || s[k]=='*') return ALT_FORMAT;
        sum ^= s[k];
        buf[k]=(char)s[k];
        if (s[k]==',') {
            if (nf==16) return ALT_FORMAT;
            buf[k]=0;
            f[nf++]=buf+k+1;
        }
    }
    buf[n-3]=0;
    if (sum!=16*h+l) return ALT_SUM;
    if (nf<11 || strcmp(f[10],"M")) return ALT_UNIT;
    int t, sats, dop, dm;
    if (!alt_number(f[1],0,&t) || strlen(f[1])<6 || (f[1][6] && f[1][6]!='.') ||
        t>=2400000 || t/1000%100>=60 || t/10%100>=60) return ALT_TIME;
    if (!alt_coord(f[2],4,9000) || !alt_coord(f[4],5,18000) || (strcmp(f[3],"N") && strcmp(f[3],"S")) ||
        (strcmp(f[5],"E") && strcmp(f[5],"W"))) return ALT_COORD;
    if (!strcmp(f[6],"6")) return ALT_ESTIMATED;
    if (strlen(f[6])!=1 || !strchr("1245",*f[6])) return ALT_QUALITY;
    if (strlen(f[7])>2 || strchr(f[7],'.') || !alt_number(f[7],0,&sats) || sats<40) return ALT_SATS;
    if (!alt_number(f[8],0,&dop) || dop<1 || dop>50) return ALT_HDOP;
    if (!alt_number(f[9],1,&dm) || dm<=-4995 || dm>=89995) return ALT_HEIGHT;
    *utc=(t/100000*3600+t/1000%100*60+t/10%100)*10+t%10;
    return (dm+(dm<0 ? -5 : 5))/10;
}
static int alt_frame(const uint8_t *m, size_t len, int *utc) {
    if (len<10 || len>4096 || m[0]!=64 || m[1]!=64 || be16(m+2)!=len ||
        be16(m+4)!=0xfffb) return ALT_SKIP;
    int found=ALT_SKIP;
    for (size_t i=6; i<len;) {
        if (len-i<4) return ALT_PACKET;
        size_t n=be16(m+i);
        if (n<4 || n>len-i) return ALT_PACKET;
        if (be16(m+i+2)==0) {
            int a=alt_sentence(m+i+4,n-4,utc);
            if (a!=ALT_SKIP) {
                if (found!=ALT_SKIP) return ALT_MULTI;
                found=a;
            }
        }
        i+=n;
    }
    return found;
}
/* Keep only the latest sample in RAM. Duplicate fixes must not renew the TTL. */
static void observe_alt(const uint8_t *m, size_t len) {
    static int prev=-1, fd=-1;
    static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
    int utc=-1, a=alt_frame(m,len,&utc);
    if (a==ALT_SKIP || pthread_mutex_trylock(&lock)!=0) return;
    if (a < -500) utc=-1;
    if (utc>=0 && prev>=0) {
        int dt=(utc-prev+864000)%864000;
        if (!dt || dt>=432000) goto done;
    }
    if (fd<0) {
        struct stat st;
        if (lstat(ALT_STATE,&st)==0 && S_ISREG(st.st_mode) && st.st_uid==geteuid())
            (void)unlink(ALT_STATE);
        fd=open(ALT_STATE,O_WRONLY|O_CREAT|O_EXCL|O_NONBLOCK,0644);
        if (fd<0) goto done;
    }
    char line[32];
    int count=snprintf(line,sizeof(line),"%010ld %04d\n",(long)time(NULL),a+1000);
    if (count==16 && lseek(fd,0,SEEK_SET)==0 && write(fd,line,16)==16 && utc>=0)
        prev=utc;
done:
    pthread_mutex_unlock(&lock);
}
