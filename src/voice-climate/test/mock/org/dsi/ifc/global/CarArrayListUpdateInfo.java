package org.dsi.ifc.global;
public final class CarArrayListUpdateInfo {
    public int asgID;
    public int transactionID;
    public int recordContent;
    public int arrayContent;
    public int startElement;
    public int numOfElements;
    public CarArrayListUpdateInfo() {}
    public CarArrayListUpdateInfo(int a, int t, int r, int ac, int s, int n) {
        this.asgID = a; this.transactionID = t; this.recordContent = r;
        this.arrayContent = ac; this.startElement = s; this.numOfElements = n;
    }
}
