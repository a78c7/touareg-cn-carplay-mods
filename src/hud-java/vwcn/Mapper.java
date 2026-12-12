/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

/**
 * iAP2 路线指引转向类型 -> 大众 BAP NavSD 仪表/HUD 图标与方向角映射表。
 *
 * 输出 int[2] = { mainElement, direction }：
 * - mainElement：BAP NavSD 转向图标主元素编码（如 FOLLOW_STREET=11, TURN=13, UTURN=25 等）；
 * - direction：BAP 256 格圆周方向（0=直行, 32=稍左, 64=左转, 96=锐左, 128=掉头, 160=锐右, 192=右转, 224=稍右）。
 */
public final class Mapper {
    // BAP NavSD 主元素编码
    public static final int NO_SYMBOL = 0;
    public static final int NO_INFO = 1;
    public static final int ARRIVED = 3;
    public static final int FOLLOW_STREET = 11;
    public static final int CHANGE_LANE = 12;
    public static final int TURN = 13;
    public static final int EXIT_RIGHT = 15;
    public static final int EXIT_LEFT = 16;
    public static final int ROUNDABOUT_TRS_RIGHT = 21;
    public static final int ROUNDABOUT_TRS_LEFT = 22;
    public static final int UTURN = 25;
    public static final int EXIT_ROUNDABOUT_TRS_RIGHT = 26;
    public static final int EXIT_ROUNDABOUT_TRS_LEFT = 27;

    // BAP 方向编码（360° 映射为 0..255，逆时针递增）
    public static final int DIR_STRAIGHT = 0;
    public static final int DIR_SLIGHT_LEFT = 32;
    public static final int DIR_LEFT = 64;
    public static final int DIR_SHARP_LEFT = 96;
    public static final int DIR_UTURN = 128;
    public static final int DIR_SHARP_RIGHT = 160;
    public static final int DIR_RIGHT = 192;
    public static final int DIR_SLIGHT_RIGHT = 224;

    // 路口类型与靠左/靠右通行
    public static final int JUNCTION_SINGLE_INTERSECTION = 0;
    public static final int JUNCTION_ROUNDABOUT = 1;
    public static final int DRIVING_SIDE_RIGHT = 0;
    public static final int DRIVING_SIDE_LEFT = 1;

    // 16 方位环岛出口角度查找表（-180°..+180°，每 22.5° 一档）
    private static final int[] ANGLE16_DIR = new int[] {
        128, 112, 96, 80, 64, 48, 32, 16, 0, 240, 224, 208, 192, 176, 160, 144, 128
    };

    private Mapper() {}

    /**
     * 将 iAP2 Maneuver 描述映射为 { mainElement, direction }。
     *
     * @param maneuverType iAP2 转向类型（-1..53）
     * @param turnAngle    出口/转向角度（度，无效值 ±1000）
     * @param junctionType 路口类型（0=普通路口, 1=环岛）
     * @param drivingSide  通行侧（0=靠右行驶, 1=靠左行驶）
     */
    public static int[] map(int maneuverType, int turnAngle, int junctionType, int drivingSide) {
        boolean leftSide = (drivingSide == DRIVING_SIDE_LEFT);

        if (maneuverType == -1) {
            return new int[] { NO_SYMBOL, DIR_STRAIGHT };
        }
        if (maneuverType == 0 || maneuverType == 5 || maneuverType == 15 || maneuverType == 17) {
            return new int[] { FOLLOW_STREET, DIR_STRAIGHT };
        }
        if (maneuverType == 10 || maneuverType == 12 || maneuverType == 27) {
            return new int[] { ARRIVED, DIR_STRAIGHT };
        }
        if (maneuverType == 52) {
            return new int[] { CHANGE_LANE, DIR_LEFT };
        }
        if (maneuverType == 53) {
            return new int[] { CHANGE_LANE, DIR_RIGHT };
        }
        if (maneuverType == 11 || maneuverType == 16 || maneuverType == 51) {
            return new int[] { TURN, directionFromTurnAngle(turnAngle) };
        }
        if (maneuverType == 19) {
            return new int[] { leftSide ? ROUNDABOUT_TRS_LEFT : ROUNDABOUT_TRS_RIGHT, DIR_UTURN };
        }
        if (maneuverType == 6) {
            return new int[] { TURN, leftSide ? DIR_LEFT : DIR_RIGHT };
        }

        // 非普通路口（环岛场景）
        if (junctionType != JUNCTION_SINGLE_INTERSECTION) {
            if (junctionType != JUNCTION_ROUNDABOUT) {
                return new int[] { NO_INFO, DIR_STRAIGHT };
            }
            if (maneuverType == 7) {
                return new int[] {
                    leftSide ? EXIT_ROUNDABOUT_TRS_LEFT : EXIT_ROUNDABOUT_TRS_RIGHT,
                    leftSide ? DIR_LEFT : DIR_RIGHT
                };
            }
            if (maneuverType >= 28 && maneuverType <= 46) {
                return new int[] {
                    leftSide ? ROUNDABOUT_TRS_LEFT : ROUNDABOUT_TRS_RIGHT,
                    directionFromAngle16(turnAngle)
                };
            }
            return new int[] { NO_INFO, DIR_STRAIGHT };
        }

        // 普通路口分支
        int main;
        int dir;
        switch (maneuverType) {
            case 3: // STRAIGHT_AHEAD
                main = TURN;
                dir = DIR_STRAIGHT;
                break;
            case 1: // LEFT_TURN
                main = TURN;
                dir = DIR_LEFT;
                break;
            case 2: // RIGHT_TURN
                main = TURN;
                dir = DIR_RIGHT;
                break;
            case 13: // KEEP_LEFT
            case 49: // SLIGHT_LEFT_TURN
                main = TURN;
                dir = DIR_SLIGHT_LEFT;
                break;
            case 14: // KEEP_RIGHT
            case 50: // SLIGHT_RIGHT_TURN
                main = TURN;
                dir = DIR_SLIGHT_RIGHT;
                break;
            case 47: // SHARP_LEFT_TURN
                main = TURN;
                dir = DIR_SHARP_LEFT;
                break;
            case 48: // SHARP_RIGHT_TURN
                main = TURN;
                dir = DIR_SHARP_RIGHT;
                break;
            case 4:  // U_TURN
            case 18: // START_ROUTE_WITH_U_TURN
            case 26: // U_TURN_WHEN_POSSIBLE
                main = UTURN;
                dir = leftSide ? DIR_RIGHT : DIR_LEFT;
                break;
            case 8: // OFF_RAMP
                main = leftSide ? EXIT_LEFT : EXIT_RIGHT;
                dir = leftSide ? DIR_SLIGHT_LEFT : DIR_SLIGHT_RIGHT;
                break;
            case 9: // ON_RAMP
                main = TURN;
                dir = (leftSide && ((long) turnAngle & 0xFFFFFFFFL) > 179L)
                    ? DIR_SLIGHT_LEFT : DIR_SLIGHT_RIGHT;
                break;
            case 22: // HIGHWAY_OFF_RAMP_LEFT
                main = EXIT_LEFT;
                dir = DIR_SLIGHT_LEFT;
                break;
            case 23: // HIGHWAY_OFF_RAMP_RIGHT
                main = EXIT_RIGHT;
                dir = DIR_SLIGHT_RIGHT;
                break;
            case 24: // ARRIVE_DESTINATION_LEFT
            case 25: // ARRIVE_DESTINATION_RIGHT
                main = ARRIVED;
                dir = (maneuverType == 24) ? DIR_LEFT : DIR_RIGHT;
                break;
            case 20: // LEFT_TURN_AT_END
                main = TURN;
                dir = dirFromEndOfRoadAngleLeft(turnAngle);
                break;
            case 21: // RIGHT_TURN_AT_END
                main = TURN;
                dir = dirFromEndOfRoadAngleRight(turnAngle);
                break;
            default:
                main = NO_INFO;
                dir = DIR_STRAIGHT;
                break;
        }
        dir = applyDsiNavBapDirectionOverride(maneuverType, dir);
        return new int[] { main, dir };
    }

    /** 将非特殊转向的斜向角度收敛到标准正交 4 方向，适配原厂 BAP NavSD 箭头字形。 */
    private static int applyDsiNavBapDirectionOverride(int maneuverType, int dir) {
        if (maneuverType == 6 || maneuverType == 7 || maneuverType == 19
            || maneuverType == 4 || maneuverType == 18 || maneuverType == 26
            || (maneuverType >= 28 && maneuverType <= 46)
            || maneuverType == 8 || maneuverType == 9 || maneuverType == 22 || maneuverType == 23
            || maneuverType == 13 || maneuverType == 14 || maneuverType == 49 || maneuverType == 50
            || maneuverType == 47 || maneuverType == 48) {
            return dir;
        }
        if (dir == DIR_SLIGHT_LEFT || dir == DIR_LEFT || dir == DIR_SHARP_LEFT) {
            return DIR_LEFT;
        }
        if (dir == DIR_SLIGHT_RIGHT || dir == DIR_RIGHT || dir == DIR_SHARP_RIGHT) {
            return DIR_RIGHT;
        }
        if (dir == DIR_UTURN) {
            return DIR_UTURN;
        }
        return DIR_STRAIGHT;
    }

    public static int directionFromAngle16(int angleDeg) {
        int clamped = angleDeg;
        if (clamped > 180) clamped = 180;
        if (clamped < -180) clamped = -180;
        int idx = (int) Math.floor((double) (clamped + 180) / 22.5 + 0.5);
        if (idx < 0) idx = 0;
        if (idx > 16) idx = 16;
        return ANGLE16_DIR[idx];
    }

    private static int directionFromTurnAngle(int angleDeg) {
        if (angleDeg == 0 || angleDeg == 1000 || angleDeg == -1000) {
            return DIR_STRAIGHT;
        }
        return angleDeg < 0 ? DIR_LEFT : DIR_RIGHT;
    }

    private static int dirFromEndOfRoadAngleLeft(int angleDeg) {
        if (angleDeg < 0 && angleDeg >= -180) {
            if (angleDeg >= -67) return DIR_SLIGHT_LEFT;
            if (angleDeg < -112) return DIR_SHARP_LEFT;
        }
        return DIR_LEFT;
    }

    private static int dirFromEndOfRoadAngleRight(int angleDeg) {
        if (angleDeg > 0 && angleDeg <= 180) {
            if (angleDeg <= 67) return DIR_SLIGHT_RIGHT;
            if (angleDeg > 112) return DIR_SHARP_RIGHT;
        }
        return DIR_RIGHT;
    }
}
