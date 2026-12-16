package de.esolutions.fw.comm.asi.navigation.esoposproviderfull.impl;
import de.esolutions.fw.comm.asi.navigation.esoposproviderfull.*;
/** Test only. Never packaged. */
public class EsoPosProviderFullProxy {
    public static EsoPosProviderFullProxy latest;
    public boolean alive,error,closed,subscribed,configured;
    public EsoPosProviderFullReply listener;
    public EsoPosProviderFullProxy(int id,EsoPosProviderFullReply l){
        if(id!=0)throw new AssertionError();
        listener=l;
        latest=this;
    }
    public EsoPosProviderFullProxy getProxy(){return this;}
    public boolean connectAsync(){return true;}
    public boolean disconnectAsync(){closed=true;return true;}
    public boolean isAlive(){return alive;}
    public boolean isError(){return error;}
    public void setConfig(sConfig c){configured=c!=null;}
    public void setNotification(){subscribed=true;}
    public void setActive(boolean active){
        if(!active||!configured||!subscribed)throw new AssertionError();
        listener.updateState(2);
    }
}
