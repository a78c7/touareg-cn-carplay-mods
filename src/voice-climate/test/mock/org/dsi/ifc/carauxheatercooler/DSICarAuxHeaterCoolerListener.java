package org.dsi.ifc.carauxheatercooler;
import org.dsi.ifc.base.DSIListener;
public interface DSICarAuxHeaterCoolerListener extends DSIListener {
    void updateAuxHeaterCoolerOnOff(boolean on, int flag);
}
