package vwcn;
import de.esolutions.fw.comm.asi.navigation.esoposproviderfull.impl.EsoPosProviderFullProxy;
public class AltitudeTest {
    static int count;
    static final int NONE=Integer.MIN_VALUE;
    static void check(boolean b){count++; if(!b)throw new AssertionError("check "+count+" "+OriginalGps.reason());}
    static String wrap(String p){
        int sum=0;
        for(int i=0;i<p.length();i++)sum^=p.charAt(i);
        return "$"+p+"*"+Integer.toHexString(256+sum).substring(1)+"\r\n";
    }
    static String frame(String time,String value){
        return wrap("GPGGA,"+time+".00,4807.038000,N,01131.000000,E,1,08,0.9,"+value+",M,,M,,");
    }
    static void send(String t,String h){
        EsoPosProviderFullProxy.latest.listener.updatePosition(null,new String[]{frame(t,h)});
    }
    static void expect(int v){check(Altitude.current()==v);}
    static void rejected(String s,String reason){
        Gga g=new Gga(new String[]{s});
        check(g.metres==NONE && reason.equals(g.reason));
    }
    public static void main(String[] args){
        MonoTick.ticks=160;
        OriginalGps.poll(16000);
        EsoPosProviderFullProxy p=EsoPosProviderFullProxy.latest;
        check(p!=null&&!p.configured);
        p.alive=true;OriginalGps.poll(17000);
        check(p.configured && p.subscribed);
        send("235958","12.0");expect(NONE);
        send("235959","0.0");expect(0);
        send("000000","-14.7");expect(-15);
        send("235959","28.0");expect(-15);
        MonoTick.ticks+=29;
        send("000000","39.0");expect(-15);
        MonoTick.ticks++;expect(NONE);
        Altitude.position(99,2,12);expect(99);
        send("000001","3.2");expect(3);
        send("000002","");expect(99);
        Altitude.position(0,2,12);expect(NONE);
        Altitude.position(-13,2,8);expect(-13);
        Altitude.position(45,0,0);expect(NONE);
        send("000003","40.0");expect(40);
        p.listener.updateState(3);expect(NONE);
        send("000004","44");expect(NONE);
        p.listener.updateState(2);send("000005","20");expect(20);
        p.error=true;OriginalGps.poll(20000);expect(NONE);check(p.closed);
        OriginalGps.poll(49999);check(p==EsoPosProviderFullProxy.latest);
        OriginalGps.poll(50000);
        EsoPosProviderFullProxy q=EsoPosProviderFullProxy.latest;
        check(q!=p);
        q.alive=true;OriginalGps.poll(51000);
        p.listener.updatePosition(null,new String[]{frame("000010","333")});expect(NONE);
        send("111111","123.0");expect(NONE);
        send("111112","-0.5");expect(-1);
        OriginalGps.stop();expect(NONE);check(q.closed);
        String base="GPGGA,123456.00,4807.038000,N,01131.000000,E,1,08,0.9,22.0,M,,M,,";
        rejected(wrap(base.replace(",1,08",",6,08")),"estimated");
        rejected(wrap(base.replace(",1,08",",0,08")),"quality");
        rejected(wrap(base.replace(",08,",",03,")),"satellites");
        rejected(wrap(base.replace("0.9","6.0")),"precision");
        rejected(wrap(base.replace("22.0","")),"height");
        rejected(wrap(base.replace("22.0","9000")),"height");
        rejected(wrap(base.replace("22.0","NaN")),"height");
        rejected(wrap(base.replace("123456","126060")),"time");
        rejected(wrap(base.replace("4807","4860")),"coordinate");
        rejected(wrap(base.replace(",M,",",F,")),"unit");
        rejected(wrap(base).replace("22.0","21.0"),"checksum");
        rejected("$"+base,"format");
        check(new Gga(new String[]{wrap(base),wrap(base)}).metres==NONE);
        check(new Gga(new String[]{wrap(base.replace("GPGGA","GNGGA"))}).metres==22);
        check(new Gga(null).metres==NONE);
        System.out.println("AltitudeTest PASS "+count+" checks");
    }
}
