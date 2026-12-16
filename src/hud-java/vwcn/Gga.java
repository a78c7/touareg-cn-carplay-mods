/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

/** NMEA field 9 is orthometric height in metres. Never retain input strings. */
final class Gga {
    static final int NONE=Integer.MIN_VALUE;
    int metres=NONE, utc=-1;
    String reason="absent";

    // Fixed decimal, tenths. Exponents, NaN, and partial conversions are invalid.
    private static int number(String s, boolean signed) {
        int start=signed && s.startsWith("-") ? 1 : 0;
        int point=s.indexOf('.');
        int end=point<0?s.length():point;
        if (end<=start || end-start>6 || point==s.length()-1) return NONE;
        int n=0;
        for (int i=start;i<s.length();i++) {
            if (i==point) continue;
            int d=s.charAt(i)-'0';
            if (d<0 || d>9) return NONE;
            if (i<end || i==end+1) n=n*10+d;
        }
        if (point<0) n*=10;
        return start==0?n:-n;
    }

    private static boolean coord(String s,int digits,int limit) {
        if (s.indexOf('.')!=digits) return false;
        int n=number(s,false);
        if (n<0 || n/10%100>=60 || n>limit*10) return false;
        if (n==limit*10)
            for (int i=digits+1;i<s.length();i++) if (s.charAt(i)!='0') return false;
        return true;
    }

    static boolean forward(int t, int last) {
        if (last<0) return true;
        int delta=(t-last+864000)%864000;
        return delta>0 && delta<432000;
    }

    private static int talkerPriority(String s) {
        if (s.startsWith("$GNGGA,")) return 2; // 多星系融合解优先
        if (s.startsWith("$GPGGA,") || s.startsWith("$BDGGA,") || s.startsWith("$GBGGA,")) return 1;
        return 0;
    }

    Gga(String[] lines) {
        if (lines == null || lines.length > 64) return;
        int bestPrio = -1;
        int bestMetres = NONE;
        int bestUtc = -1;
        String lastFail = "absent";
        int seen = 0;
        int[] parsed = new int[2]; // [0]=metres, [1]=utc

        for (int i = 0; i < lines.length && seen < 64; i++) {
            String block = lines[i];
            if (block == null || block.length() == 0) continue;
            if (block.length() > 4096) {
                if (talkerPriority(block) > 0 && bestPrio < 0) lastFail = "length";
                continue;
            }
            int len = block.length();
            int pos = 0;
            while (pos < len && seen < 64) {
                while (pos < len) {
                    char c = block.charAt(pos);
                    if (c != '\r' && c != '\n' && c != 0) break;
                    pos++;
                }
                if (pos >= len) break;
                int end = pos;
                while (end < len) {
                    char c = block.charAt(end);
                    if (c == '\r' || c == '\n' || c == 0) break;
                    end++;
                }
                String s = (pos == 0 && end == len) ? block : block.substring(pos, end);
                pos = end + 1;
                int prio = talkerPriority(s);
                if (prio == 0) continue;
                seen++;
                parsed[0] = NONE;
                parsed[1] = -1;
                String res = parse(s, parsed);
                if ("valid".equals(res)) {
                    if (prio >= bestPrio) {
                        bestPrio = prio;
                        bestMetres = parsed[0];
                        bestUtc = parsed[1];
                    }
                } else if (bestPrio < 0) {
                    lastFail = res;
                }
            }
        }
        if (bestPrio >= 0) {
            metres = bestMetres;
            utc = bestUtc;
            reason = "valid";
        } else {
            reason = lastFail;
        }
    }

    private static String parse(String s, int[] out) {
        int end = s.length();
        if (end > 100) return "length";
        while (end > 0 && (s.charAt(end - 1) == '\r' || s.charAt(end - 1) == '\n' || s.charAt(end - 1) == 0)) end--;
        if (end < 20 || end > 96 || s.charAt(end - 3) != '*') return "format";
        int sum = 0;
        for (int i = 1; i < end - 3; i++) {
            int c = s.charAt(i);
            if (c < 32 || c > 126 || c == '*') return "format";
            sum ^= c;
        }
        int a = Character.digit(s.charAt(end - 2), 16), b = Character.digit(s.charAt(end - 1), 16);
        if (a < 0 || b < 0 || sum != a * 16 + b) return "checksum";
        String[] f = new String[16];
        int k = 0, start = 1;
        for (int i = 1; i <= end - 3; i++) {
            if (i == end - 3 || s.charAt(i) == ',') {
                if (k >= f.length) return "format";
                f[k++] = s.substring(start, i);
                start = i + 1;
            }
        }
        if (k < 11 || !"M".equals(f[10])) return "unit";
        int t = number(f[1], false);
        if (t < 0 || f[1].length() < 6 || (f[1].length() > 6 && f[1].charAt(6) != '.') ||
            t >= 2400000 || t / 1000 % 100 >= 60 || t / 10 % 100 >= 60) return "time";
        if (!coord(f[2], 4, 9000) || !coord(f[4], 5, 18000) ||
            !("N".equals(f[3]) || "S".equals(f[3])) ||
            !("E".equals(f[5]) || "W".equals(f[5]))) return "coordinate";
        // 接受 1=GPS, 2=DGPS, 4=RTK固定, 5=RTK浮点, 6=惯导/驻车推算
        if (f[6].length() != 1 || "12456".indexOf(f[6]) < 0) return "quality";
        if (f[7].length() > 2 || f[7].indexOf('.') >= 0 || number(f[7], false) < 40) return "satellites";
        // 允许空 HDOP（部分惯导/驻车推算帧省略），非空时上限放宽至 8.0
        if (f[8].length() > 0) {
            int hdop = number(f[8], false);
            if (hdop < 1 || hdop > 80) return "precision";
        }
        int dm = number(f[9], true);
        if (dm <= -4995 || dm >= 89995) return "height";
        out[1] = (t / 100000 * 3600 + t / 1000 % 100 * 60 + t / 10 % 100) * 10 + t % 10;
        out[0] = (dm + (dm < 0 ? -5 : 5)) / 10;
        return "valid";
    }
}
