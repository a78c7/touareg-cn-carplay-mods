package org.dsi.ifc.cardrivingcharacteristics;
import org.dsi.ifc.base.DSIListener;
public interface DSICarDrivingCharacteristics {
    int ATTR_SUSPENSIONCONTROLVIEWOPTIONS = 100;
    int ATTR_CHARISMAVIEWOPTIONS = 101;
    int ATTR_CHARISMAACTIVEPROFILE = 1;
    int ATTR_SUSPENSIONCONTROLLIFTMODE = 2;
    int ATTR_SUSPENSIONCONTROLCURRENTLEVEL = 3;
    int CHARISMAPROFILES_COMFORT = 1;
    int CHARISMAPROFILES_AUTO_NORMAL = 2;
    int CHARISMAPROFILES_DYNAMIC = 3;
    int CHARISMAPROFILES_OFFROAD_ALLROAD = 4;
    int CHARISMAPROFILES_EFFICIENCY = 5;
    int CHARISMAPROFILES_SPORT_RACE = 6;
    int CHARISMAPROFILES_INDIVIDUAL = 7;
    int CHARISMAPROFILES_OFFROADLEVEL2 = 10;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
    void setCharismaActiveProfile(int p);
    void setSuspensionControlLiftMode(boolean on);
    void setSuspensionControlLoadingMode(boolean on);
}
