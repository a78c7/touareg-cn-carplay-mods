package de.vw.mib.asl.api.navbap;

public interface ASLNavBAPAPI {
    void updateBapDistanceToDestination(int distance, int unit, boolean stopover);
    void updateBapDistanceToNextManeuver(int distance, int unit, boolean bargraphOn, int bargraph);
    void updateBapLaneGuidance(INavLaneGuidanceDataNavBap[] lanes, boolean visible);
    void updateBapTimeToDestination2(int hours, int minutes, int timeFormat);
    void updateBapTurnToInfo(String street, String signPost);
}
