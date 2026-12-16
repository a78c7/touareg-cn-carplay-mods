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
#define FIX(t,q,s,h,a) "GPGGA," t ",4807.038,N,01131.000,E," q "," s "," h "," a ",M,,M,,"
int main(int argc,char **argv){
    int utc=0;
    uint8_t m[200]={0};
    if(argc==2){
        size_t n=frame(m,argv[1]);uint8_t orig[200];memcpy(orig,m,n);
        observe_alt(m,n);assert(memcmp(m,orig,n)==0);
        return 0;
    }
#define CHECK(str,expected) do {size_t nn=frame(m,str);assert(alt_frame(m,nn,&utc)==expected);}while(0)
    CHECK(FIX("123519.00","1","08","0.9","545.4"),545);
    CHECK("GNGGA,123519,4807.038,N,01131.000,E,2,08,0.9,-12.6,M,46.9,M,,",-13);
    CHECK(FIX("123519","1","08","0.9","0.0"),0);
    CHECK(FIX("123519","1","08","0.9",""),ALT_HEIGHT);
    CHECK(FIX("123519","0","08","0.9","100"),ALT_QUALITY);
    CHECK(FIX("123519","6","22","0.7","407.0"),ALT_ESTIMATED);
    CHECK(FIX("123519","1","03","0.9","100"),ALT_SATS);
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
    CHECK("GPGGA,123456.00,4846.529886,N,01127.054918,E,6,22,0.7,407.0,M,,M,,",ALT_ESTIMATED);
    CHECK("GPGGA,123456.00,4846.529886,N,01127.054918,E,1,22,0.7,0.0,M,,M,,",0);
    CHECK("GPGGA,123456.00,4846.529886,N,01127.054918,E,1,22,0.7,4.0,F,,M,,",ALT_UNIT);
    CHECK("GPGGA,123456.00,4860.000000,N,01127.054918,E,1,22,0.7,4.0,M,,M,,",ALT_COORD);
    puts("PASS C GGA: OEM layout, quality, ranges, truncations, 50000 mutations");
}
