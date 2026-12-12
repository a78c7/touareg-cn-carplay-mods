#!/bin/sh
# 构建 VWPopupFilter.jar（Java 1.4 字节码 major=48 minor=0，适配 MH2p IBM J9 Foundation 1.1）。
# v25.0 安全过渡壳：若 Bundle 97 (VWClusterNav_v6.jar) 存在则零线程静默让位，独立装机则直调适配过滤。
# 用法：JDK8=/path/to/jdk8 ./build.sh
set -e
cd "$(dirname "$0")"

: "${JDK8:?请设置 JDK8 为 JDK 8 目录（例如 JDK8=/path/to/jdk8）}"
if [ ! -x "$JDK8/bin/javac" ] || [ ! -x "$JDK8/bin/jar" ]; then
    echo "ERROR: $JDK8/bin/javac 或 jar 不存在或不可执行" >&2
    exit 1
fi

APP_VER=$(sed 's/[[:space:]]//g' ../../tools/VERSION 2>/dev/null || echo "dev")
[ -n "$APP_VER" ] || APP_VER="dev"

rm -rf out && mkdir -p out/stubs out/gen/vwpopup out/classes

cat > out/gen/vwpopup/BuildInfo.java <<EOF
package vwpopup;

final class BuildInfo {
    static final String VERSION = "$APP_VER";
    private BuildInfo() {}
}
EOF

STUB_SRCS=$(find stubs -name '*.java' ! -name '._*' | sort)
if [ -n "${JCL:-}" ]; then
    "$JDK8/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -bootclasspath "$JCL" -d out/stubs $STUB_SRCS
    "$JDK8/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -bootclasspath "$JCL" -cp out/stubs -d out/classes vwpopup/*.java out/gen/vwpopup/BuildInfo.java
else
    "$JDK8/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -d out/stubs $STUB_SRCS
    "$JDK8/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -cp out/stubs -d out/classes vwpopup/*.java out/gen/vwpopup/BuildInfo.java
fi

printf 'Manifest-Version: 1.0\r\nImplementation-Title: VWPopupFilter\r\nImplementation-Version: %s\r\n\r\n' "$APP_VER" > out/MANIFEST.MF
(cd out/classes && "$JDK8/bin/jar" cfm ../../VWPopupFilter.jar ../MANIFEST.MF vwpopup/*.class)

python3 ../../tools/check_j9_jar.py --pkg vwpopup VWPopupFilter.jar
echo "built VWPopupFilter.jar ($APP_VER)"
