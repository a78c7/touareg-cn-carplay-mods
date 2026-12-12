package org.dsi.ifc.carseat;
import org.dsi.ifc.base.DSIListener;
public interface DSICarSeatListener extends DSIListener {
    void updateSeatViewOptions(SeatViewOptions vo, int flag);
    void updateSeatMassageData1RL(MassageData d, int flag);
    void updateSeatMassageData1RR(MassageData d, int flag);
    void updateSeatMassageSwitcher1RL(boolean on, int flag);
    void updateSeatMassageSwitcher1RR(boolean on, int flag);
}
