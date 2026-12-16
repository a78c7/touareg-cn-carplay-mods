#include <stdlib.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <assert.h>
static uint16_t be16(const uint8_t *p) {return (p[0]<<8)|p[1];}
#define ALT_STATE "vwcn_gga_alt.state"
#include "altitude.h"
static size_t frame(uint8_t *m,const char *gga) {
    unsigned sum=0;
    for(const char *s=gga;*s;s++)sum^=*s;
    int n=snprintf((char*)m+10,140,"$%s*%02X\r\n",gga,sum)+11;
    m[0]=m[1]=64;m[2]=m[6]=m[8]=m[9]=0;m[3]=n;m[4]=255;m[5]=251;m[7]=n-6;
    return (size_t)n;
}
static size_t frame_raw(uint8_t *m, const char *payload, size_t plen) {
    size_t n = 10 + plen;
    m[0]=m[1]=64; m[2]=(uint8_t)(n>>8); m[3]=(uint8_t)(n&255);
    m[4]=255; m[5]=251;
    size_t p = plen + 4;
    m[6]=(uint8_t)(p>>8); m[7]=(uint8_t)(p&255);
    m[8]=m[9]=0;
    memcpy(m+10, payload, plen);
    return n;
}
static int fmt_nmea(char *dst, size_t cap, const char *body) {
    unsigned sum=0;
    for(const char *s=body;*s;s++) sum^=(unsigned char)*s;
    return snprintf(dst, cap, "$%s*%02X\r\n", body, sum);
}
#define FIX(t,q,s,h,a) "GPGGA," t ",4807.038,N,01131.000,E," q "," s "," h "," a ",M,,M,,"
int main(int argc,char **argv){
    int utc=0;
    uint8_t m[1024]={0};
    if(argc==2){
        size_t n=frame(m,argv[1]);uint8_t orig[200];memcpy(orig,m,n);
        observe_alt(m,n);assert(memcmp(m,orig,n)==0);
        return 0;
    }
#define CHECK(str,expected) do {size_t nn=frame(m,str);assert(alt_frame(m,nn,&utc)==expected);}while(0)
    CHECK(FIX("123519.00","1","08","0.9","545.4"),545);
    CHECK("GNGGA,123519,4807.038,N,01131.000,E,2,08,0.9,-12.6,M,46.9,M,,",-13);
    CHECK("BDGGA,123519,4807.038,N,01131.000,E,1,08,1.2,128.4,M,,M,,",128);
    CHECK("GBGGA,123519,4807.038,N,01131.000,E,4,08,1.5,256.6,M,,M,,",257);
    CHECK(FIX("123519","1","08","0.9","0.0"),0);
    CHECK(FIX("123519","1","08","0.9",""),ALT_HEIGHT);
    CHECK(FIX("123519","0","08","0.9","100"),ALT_QUALITY);
    CHECK(FIX("123519","3","08","0.9","100"),ALT_QUALITY);
    CHECK(FIX("123519","5","08","2.0","310.2"),310);
    CHECK(FIX("123519","6","22","0.7","407.0"),407);
    CHECK(FIX("123519","1","03","0.9","100"),ALT_SATS);
    CHECK(FIX("123519","1","08","8.0","100"),100);
    CHECK(FIX("123519","1","08","8.1","100"),ALT_HDOP);
    CHECK(FIX("123519","1","08","9.9","100"),ALT_HDOP);
    CHECK(FIX("123519","1","08","0.9","100000.0"),ALT_HEIGHT);
    CHECK(FIX("123519","1","08","0.9","nan"),ALT_HEIGHT);
    CHECK(FIX("126319","1","08","0.9","100"),ALT_TIME);
    CHECK("GPRMC,123519,A",ALT_SKIP);
    size_t n=frame(m,FIX("123519","1","08","0.9","545.4"));
    m[19]^=1;assert(alt_frame(m,n,&utc)==ALT_SUM);m[19]^=1;
    for(size_t z=0;z<n;z++)assert(alt_frame(m,z,&utc)<0);
    for(int i=0;i<50000;i++){
        size_t j=rand()%n;uint8_t old=m[j];m[j]=rand()&255;
        (void)alt_frame(m,n,&utc);m[j]=old;
    }
    CHECK(FIX("235959.99","1","08","0.9","-0.5"),-1);
    CHECK(FIX("000000.00","1","08","0.9","0"),0);
    CHECK(FIX("123456","1","08","0.9","-499.5"),ALT_HEIGHT);
    CHECK(FIX("123456","1","08","0.9","8999.5"),ALT_HEIGHT);
    CHECK("GPGGA,123456.00,4846.529886,N,01127.054918,E,6,22,0.7,407.0,M,,M,,",407);
    CHECK("GPGGA,123456.00,4846.529886,N,01127.054918,E,1,22,0.7,0.0,M,,M,,",0);
    CHECK("GPGGA,123456.00,4846.529886,N,01127.054918,E,1,22,0.7,4.0,F,,M,,",ALT_UNIT);
    CHECK("GPGGA,123456.00,4860.000000,N,01127.054918,E,1,22,0.7,4.0,M,,M,,",ALT_COORD);

    /* Multi-sentence NMEA in a single payload: RMC + GPGGA + GNGGA -> prefers GNGGA */
    {
        char multi[512];
        int o = 0;
        o += fmt_nmea(multi + o, sizeof(multi) - (size_t)o, "GPRMC,123519,A");
        o += fmt_nmea(multi + o, sizeof(multi) - (size_t)o, "GPGGA,123519,4807.038,N,01131.000,E,1,08,1.0,500.0,M,,M,,");
        o += fmt_nmea(multi + o, sizeof(multi) - (size_t)o, "GNGGA,123519,4807.038,N,01131.000,E,2,10,0.8,512.4,M,,M,,");
        size_t mn = frame_raw(m, multi, (size_t)o);
        assert(alt_frame(m, mn, &utc) == 512);
    }
    /* Multi-sentence: broken GPGGA + valid BDGGA -> valid BDGGA survives */
    {
        char multi[512];
        int o = 0;
        o += snprintf(multi + o, sizeof(multi) - (size_t)o, "$GPGGA,123519,bad*00\r\n");
        o += fmt_nmea(multi + o, sizeof(multi) - (size_t)o, "BDGGA,123520,4807.038,N,01131.000,E,1,09,3.5,88.6,M,,M,,");
        size_t mn = frame_raw(m, multi, (size_t)o);
        assert(alt_frame(m, mn, &utc) == 89);
    }
    /* observe_alt overwrites pre-existing ALT_STATE without EEXIST deadlock */
    {
        int pfd = open(ALT_STATE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        assert(pfd >= 0);
        assert(write(pfd, "0000000000 0001\n", 16) == 16);
        close(pfd);
        size_t nn = frame(m, FIX("123521.00", "1", "08", "0.9", "321.4"));
        observe_alt(m, nn);
        FILE *rf = fopen(ALT_STATE, "r");
        assert(rf != NULL);
        long ts = 0; int val = 0;
        assert(fscanf(rf, "%ld %d", &ts, &val) == 2 && val == 1321);
        fclose(rf);
        unlink(ALT_STATE);
    }
    puts("PASS C GGA: OEM layout, quality 1/2/4/5/6, HDOP<=8.0, BDGGA/GBGGA, multi-sentence, observe_alt overwrite, 50000 mutations");
}
