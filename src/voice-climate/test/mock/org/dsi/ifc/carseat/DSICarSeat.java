package org.dsi.ifc.carseat;
import org.dsi.ifc.base.DSIListener;
public interface DSICarSeat {
    int SEATPOSITION_SEAT_1RL = 1;
    int SEATPOSITION_SEAT_1RR = 2;
    int ATTR_SEATVIEWOPTIONS = 1;
    int ATTR_SEATMASSAGEDATA1RL = 10;
    int ATTR_SEATMASSAGEDATA1RR = 11;
    int ATTR_SEATMASSAGESWITCHER1RL = 12;
    int ATTR_SEATMASSAGESWITCHER1RR = 13;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
    void setSeatMassageData(int seatPos, MassageData data);
    void setSeatMassageSwitcher(int seatPos, boolean on);
}
