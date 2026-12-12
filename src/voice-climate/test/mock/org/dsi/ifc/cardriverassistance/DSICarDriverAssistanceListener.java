package org.dsi.ifc.cardriverassistance;
import org.dsi.ifc.base.DSIListener;
public interface DSICarDriverAssistanceListener extends DSIListener {
    void updateSWAViewOptions(SWAViewOptions vo, int flag);
    void updateNVViewOptions(NVViewOptions vo, int flag);
    void updateNVActivation(boolean active, int flag);
    void updateLDWHCAViewOptions(LDWHCAViewOptions vo, int flag);
    void updateLDWHCASystemOnOff(boolean on, int flag);
    void updateACCViewOptions(ACCViewOptions vo, int flag);
}
