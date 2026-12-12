package org.dsi.ifc.cardrivingcharacteristics;
import org.dsi.ifc.base.DSIListener;
public interface DSICarDrivingCharacteristicsListener extends DSIListener {
    void updateCharismaViewOptions(CharismaViewOptions vo, int flag);
    void updateSuspensionControlViewOptions(SuspensionControlViewOptions vo, int flag);
    void updateCharismaActiveProfile(int p, int flag);
    void updateSuspensionControlLiftMode(boolean on, int flag);
    void updateSuspensionControlCurrentLevel(int lvl, int flag);
}
