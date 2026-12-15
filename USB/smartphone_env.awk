# SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
# Edit one direct envs array in one carplay/carlife object. Never restore a whole
# snapshot. Accept only a one-line string array as on the supported firmware.
# Caller MUST discard output on nonzero exit (ambiguous slot/foreign preload).
BEGIN {
    cp = "LD_PRELOAD=/mnt/app/eso/bin/apps/cluster/dio_cluster.so"
    both = cp ":/mnt/app/eso/bin/apps/cluster/cl_probe.so"
    life = "LD_PRELOAD=/mnt/app/eso/bin/apps/carlife_mod/carlife_probe.so"
    logflag = "DIO_CLUSTER_LOG=1"
    key = (mod == "life" ? "carlife" : "carplay")
    if (mod != "life" && mod != "hud" && mod != "cluster") exit 1
    if (op != "add" && op != "remove") exit 1
}
function push(token) {
    result = result (result == "" ? "" : ", ") token
}
function edit(raw,    rest,token,value,kept,n,ours,logs,preloads,i) {
    rest = raw
    sub(/^[ \t]*/, "", rest)
    while (rest != "") {
        if (!match(rest, /^"([^"\\]|\\.)*"/)) exit 1
        token = substr(rest, 1, RLENGTH)
        value = substr(token, 2, length(token)-2)
        if (index(value, "LD_PRELOAD=") == 1) preloads++
        if ((mod == "life" && value == life) || (mod != "life" && (value == cp || value == both))) {
            if (ours != "") exit 1
            ours = value
        } else if (mod != "life" && value == logflag) {
            logs++
        } else {
            if (index(value, (mod == "life" ? "carlife_probe.so" : "dio_cluster.so")) ||
                (mod != "life" && index(value,"cl_probe.so"))) exit 1
            kept[++n] = token
        }
        rest = substr(rest,length(token)+1)
        sub(/^[ \t]*/, "", rest)
        if (rest == "") break
        if (!sub(/^,[ \t]*/, "", rest) || rest == "") exit 1
    }
    if (logs > 1 || (ours != "" && preloads != 1)) exit 1
    if (op == "add" && ours == "" && preloads) exit 1
    if (op == "remove" && ours == "") return raw
    if (mod == "cluster" && ours == "") exit 1
    if (mod != "life" && ((ours == "") != (logs == 0))) exit 1
    result = ""
    if (mod == "life") {
        if (op == "add") push("\"" life "\"")
    } else if (op == "add" || mod == "cluster") {
        if (mod == "cluster") ours = (op == "add" ? both : cp)
        if (ours == "") ours = cp
        push("\"" ours "\"")
        push("\"" logflag "\"")
    }
    for (i=1;i<=n;i++) push(kept[i])
    return result
}
{
    line = $0
    for (i=1;i<=length(line);i++) {
        c = substr(line,i,1)
        if (c ~ /[ \t\r]/) continue
        if (c == "\"") {
            start = i
            while (++i <= length(line)) {
                ch = substr(line,i,1)
                if (ch == "\\") i++
                else if (ch == "\"") break
            }
            if (i > length(line)) exit 1
            token = substr(line,start+1,i-start-1)
            continue
        }
        if (c == ":") {
            field = token
            token = ""
            continue
        }
        if (c == "{") {
            depth++
            if (field == key) {
                if (++objects != 1) exit 1
                slot = depth
            }
        } else if (c == "}") {
            if (depth == slot) slot = 0
            if (--depth < 0) exit 1
        } else if (c == "[" && slot && depth == slot && field == "envs") {
            if (++hits != 1) exit 1
            endpos = index(substr(line,i+1),"]")
            if (!endpos) exit 1
            updated = edit(substr(line,i+1,endpos-1))
            line = substr(line,1,i) updated substr(line,i+endpos)
            i += length(updated)+1
        }
        field = token = ""
    }
    print line
}
END { if (objects != 1 || hits != 1 || depth != 0) exit 1 }
