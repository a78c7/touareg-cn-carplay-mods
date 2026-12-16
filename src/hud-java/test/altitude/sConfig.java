package de.esolutions.fw.comm.asi.navigation.esoposproviderfull;
public class sConfig {
    public sConfig(int ms,int prediction,int coords,int mode,boolean struct,boolean nmea,boolean zfas) {
        if(ms!=1000 || prediction!=0 || coords!=0 || mode!=0 || !struct || !nmea || zfas)
            throw new AssertionError("unexpected GPS subscription");
    }
}
