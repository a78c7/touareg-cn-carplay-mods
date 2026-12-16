package de.esolutions.fw.comm.asi.navigation.esoposproviderfull;
public interface EsoPosProviderFullReply {
    void updateState(int state);
    void updatePosition(Object position, String[] sentences);
}
