#!/bin/sh
# 构建 VWClusterNav_vN.jar（Java 1.4 字节码 major=48 minor=0，适配 MH2p IBM J9 Foundation 1.1）。
# 零原厂 JAR / 零历史 JAR 依赖：内置极简手写编译期接口桩（stubs/，严禁打进产出 JAR），
# 仅需 JDK 8（javac -source 1.4 -target 1.4）与 Python 3（check_j9_jar.py 字节码门禁）。
# 用法：JDK8=/path/to/jdk8 ./build.sh [v6]
set -e
cd "$(dirname "$0")"

: "${JDK8:?请设置 JDK8 为 JDK 8 目录（例如 JDK8=/path/to/jdk8）}"
if [ ! -x "$JDK8/bin/javac" ] || [ ! -x "$JDK8/bin/jar" ]; then
    echo "ERROR: $JDK8/bin/javac 或 jar 不存在或不可执行" >&2
    exit 1
fi

V=${1:-v6}
APP_VER=$(sed 's/[[:space:]]//g' ../../tools/VERSION 2>/dev/null || echo "dev")
[ -n "$APP_VER" ] || APP_VER="dev"

rm -rf out && mkdir -p out/stubs out/gen/vwcn out/classes

# 由 tools/VERSION 动态生成 BuildInfo.java（不污染源码树）
cat > out/gen/vwcn/BuildInfo.java <<EOF
package vwcn;

final class BuildInfo {
    static final String VERSION = "$APP_VER";
    private BuildInfo() {}
}
EOF

# 1. 编译仅用于编译期的手写原厂接口桩
STUB_SRCS=$(find stubs -name '*.java' ! -name '._*' | sort)
if [ -n "${JCL:-}" ]; then
    "$JDK8/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -bootclasspath "$JCL" -d out/stubs $STUB_SRCS
    "$JDK8/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -bootclasspath "$JCL" -cp out/stubs -d out/classes vwcn/*.java out/gen/vwcn/BuildInfo.java
else
    "$JDK8/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -d out/stubs $STUB_SRCS
    "$JDK8/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -cp out/stubs -d out/classes vwcn/*.java out/gen/vwcn/BuildInfo.java
fi

# 2. 严格仅打包 vwcn/*.class，严禁将 stubs 打进 JAR
printf 'Manifest-Version: 1.0\r\nImplementation-Title: VWClusterNav\r\nImplementation-Version: %s\r\n\r\n' "$APP_VER" > out/MANIFEST.MF
(cd out/classes && "$JDK8/bin/jar" cfm "../../VWClusterNav_$V.jar" ../MANIFEST.MF vwcn/*.class)

# 3. 强制执行 J9 Foundation 1.1 字节码门禁校验
python3 ../../tools/check_j9_jar.py --pkg vwcn "VWClusterNav_$V.jar"
echo "built VWClusterNav_$V.jar ($APP_VER)"
