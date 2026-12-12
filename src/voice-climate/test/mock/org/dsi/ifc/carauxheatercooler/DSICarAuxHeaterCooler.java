package org.dsi.ifc.carauxheatercooler;
import org.dsi.ifc.base.DSIListener;
public interface DSICarAuxHeaterCooler {
    int ATTR_AUXHEATERCOOLERVIEWOPTIONS = 1;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
}
