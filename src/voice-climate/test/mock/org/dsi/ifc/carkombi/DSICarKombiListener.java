package org.dsi.ifc.carkombi;
import org.dsi.ifc.base.DSIListener;
public interface DSICarKombiListener extends DSIListener {
    void updateSIAOilInspection(SIAOilInspection data, int flag);
    void updateSIAServiceData(SIAServiceData data, int flag);
    void updateHUDViewOptions(HUDViewOptions vo, int flag);
    void updateHUDSystemOnOff(boolean on, int flag);
    void updateHUDBrightness(byte b, int flag);
    void updateHUDHeightAdjustment(byte h, int flag);
    void updateHUDColour(int col, int design, int flag);
}
