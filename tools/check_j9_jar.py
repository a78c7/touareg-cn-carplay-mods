#!/usr/bin/env python3
"""
MH2p IBM J9 (J2ME Foundation Profile 1.1 / Java 1.4) JAR 字节码门禁校验工具。

纯 Python 3 二进制解析 JAR 内所有 .class 常量池，强验：
  1. 每个 .class 文件均为 Java 1.4 字节码（major == 48 且 minor == 0）；
  2. 所有 java/* 与 javax/* 类及方法引用均在 J2ME Foundation Profile 1.1 白名单内
     （阻断 StringBuilder / System.nanoTime / Integer.valueOf / String.contains /
      String.format / java.util.concurrent / java.nio / File.setWritable 等 JDK 1.5+ API）；
  3. JAR 内无原厂包名污染（全部 .class 必须落在指定自有包前缀下，默认 vwcn/）。

用法：
  python3 tools/check_j9_jar.py [--pkg vwcn] <path/to/bundle.jar>
"""

import argparse
import re
import struct
import sys
import zipfile

# J2ME CDC 1.1 + Foundation Profile 1.1 (JSR 219) 合法 java/* 类白名单
FP11_ALLOWED_CLASSES = {
    # java.lang
    "java/lang/Object",
    "java/lang/Class",
    "java/lang/ClassLoader",
    "java/lang/String",
    "java/lang/StringBuffer",
    "java/lang/CharSequence",
    "java/lang/Comparable",
    "java/lang/Cloneable",
    "java/lang/Thread",
    "java/lang/ThreadGroup",
    "java/lang/Runnable",
    "java/lang/System",
    "java/lang/Runtime",
    "java/lang/Process",
    "java/lang/Math",
    "java/lang/Number",
    "java/lang/Boolean",
    "java/lang/Byte",
    "java/lang/Short",
    "java/lang/Integer",
    "java/lang/Long",
    "java/lang/Float",
    "java/lang/Double",
    "java/lang/Character",
    "java/lang/Void",
    "java/lang/Throwable",
    "java/lang/Error",
    "java/lang/LinkageError",
    "java/lang/NoClassDefFoundError",
    "java/lang/NoSuchMethodError",
    "java/lang/NoSuchFieldError",
    "java/lang/Exception",
    "java/lang/RuntimeException",
    "java/lang/ClassNotFoundException",
    "java/lang/NoSuchMethodException",
    "java/lang/NoSuchFieldException",
    "java/lang/IllegalAccessException",
    "java/lang/InstantiationException",
    "java/lang/InterruptedException",
    "java/lang/IllegalArgumentException",
    "java/lang/IllegalStateException",
    "java/lang/IllegalThreadStateException",
    "java/lang/NullPointerException",
    "java/lang/IndexOutOfBoundsException",
    "java/lang/ArrayIndexOutOfBoundsException",
    "java/lang/StringIndexOutOfBoundsException",
    "java/lang/NumberFormatException",
    "java/lang/SecurityException",
    "java/lang/UnsupportedOperationException",
    "java/lang/ClassCastException",
    # java.lang.reflect
    "java/lang/reflect/AccessibleObject",
    "java/lang/reflect/Array",
    "java/lang/reflect/Constructor",
    "java/lang/reflect/Field",
    "java/lang/reflect/InvocationHandler",
    "java/lang/reflect/InvocationTargetException",
    "java/lang/reflect/Member",
    "java/lang/reflect/Method",
    "java/lang/reflect/Modifier",
    "java/lang/reflect/Proxy",
    "java/lang/reflect/UndeclaredThrowableException",
    # java.io
    "java/io/BufferedInputStream",
    "java/io/BufferedOutputStream",
    "java/io/BufferedReader",
    "java/io/BufferedWriter",
    "java/io/ByteArrayInputStream",
    "java/io/ByteArrayOutputStream",
    "java/io/DataInput",
    "java/io/DataInputStream",
    "java/io/DataOutput",
    "java/io/DataOutputStream",
    "java/io/EOFException",
    "java/io/File",
    "java/io/FileDescriptor",
    "java/io/FileFilter",
    "java/io/FileInputStream",
    "java/io/FileNotFoundException",
    "java/io/FileOutputStream",
    "java/io/FileReader",
    "java/io/FileWriter",
    "java/io/FilenameFilter",
    "java/io/FilterInputStream",
    "java/io/FilterOutputStream",
    "java/io/IOException",
    "java/io/InputStream",
    "java/io/InputStreamReader",
    "java/io/OutputStream",
    "java/io/OutputStreamWriter",
    "java/io/PrintStream",
    "java/io/PrintWriter",
    "java/io/RandomAccessFile",
    "java/io/Reader",
    "java/io/Serializable",
    "java/io/UnsupportedEncodingException",
    "java/io/Writer",
    # java.util
    "java/util/AbstractCollection",
    "java/util/AbstractList",
    "java/util/AbstractMap",
    "java/util/AbstractSet",
    "java/util/ArrayList",
    "java/util/Arrays",
    "java/util/Calendar",
    "java/util/Collection",
    "java/util/Collections",
    "java/util/Comparator",
    "java/util/Date",
    "java/util/Dictionary",
    "java/util/Enumeration",
    "java/util/GregorianCalendar",
    "java/util/HashMap",
    "java/util/HashSet",
    "java/util/Hashtable",
    "java/util/Iterator",
    "java/util/LinkedList",
    "java/util/List",
    "java/util/ListIterator",
    "java/util/Locale",
    "java/util/Map",
    "java/util/Map$Entry",
    "java/util/NoSuchElementException",
    "java/util/Properties",
    "java/util/Random",
    "java/util/Set",
    "java/util/Stack",
    "java/util/StringTokenizer",
    "java/util/TimeZone",
    "java/util/Vector",
    # java.net (Foundation Profile 1.1 标准网络子集 + MH2p IBM J9 foun11 实车已验证存在的类)
    "java/net/DatagramPacket",
    "java/net/DatagramSocket",
    "java/net/Inet4Address",
    "java/net/InetAddress",
    "java/net/InetSocketAddress",
    "java/net/MulticastSocket",
    "java/net/NetworkInterface",
    "java/net/ServerSocket",
    "java/net/Socket",
    "java/net/SocketAddress",
    "java/net/SocketException",
    "java/net/SocketTimeoutException",
    "java/net/UnknownHostException",
    "java/net/URL",
    "java/net/URLConnection",
    "java/net/HttpURLConnection",
    "java/net/MalformedURLException",
}

# 即使所属类在 Foundation 1.1 白名单内，仍必须阻断的 JDK 1.5+ 新增方法
FORBIDDEN_METHODS = {
    ("java/lang/System", "nanoTime"),
    ("java/lang/System", "getenv"),
    ("java/lang/System", "console"),
    ("java/lang/System", "clearProperty"),
    ("java/lang/System", "lineSeparator"),
    ("java/lang/String", "contains"),
    ("java/lang/String", "format"),
    ("java/lang/String", "isEmpty"),
    ("java/lang/String", "codePointAt"),
    ("java/lang/String", "codePointBefore"),
    ("java/lang/String", "codePointCount"),
    ("java/lang/String", "offsetByCodePoints"),
    ("java/lang/String", "contentEquals"),
    ("java/lang/String", "matches"),
    ("java/lang/String", "replaceAll"),
    ("java/lang/String", "replaceFirst"),
    ("java/lang/String", "split"),
    ("java/lang/String", "join"),
    ("java/lang/StringBuffer", "appendCodePoint"),
    ("java/lang/StringBuffer", "codePointAt"),
    ("java/lang/StringBuffer", "trimToSize"),
    ("java/lang/Integer", "valueOf"),
    ("java/lang/Integer", "highestOneBit"),
    ("java/lang/Integer", "lowestOneBit"),
    ("java/lang/Integer", "bitCount"),
    ("java/lang/Integer", "signum"),
    ("java/lang/Integer", "reverse"),
    ("java/lang/Integer", "reverseBytes"),
    ("java/lang/Integer", "rotateLeft"),
    ("java/lang/Integer", "rotateRight"),
    ("java/lang/Integer", "compare"),
    ("java/lang/Long", "valueOf"),
    ("java/lang/Long", "bitCount"),
    ("java/lang/Long", "signum"),
    ("java/lang/Long", "reverse"),
    ("java/lang/Long", "reverseBytes"),
    ("java/lang/Long", "compare"),
    ("java/lang/Short", "valueOf"),
    ("java/lang/Byte", "valueOf"),
    ("java/lang/Character", "valueOf"),
    ("java/lang/Float", "valueOf"),
    ("java/lang/Double", "valueOf"),
    ("java/lang/Boolean", "valueOf"),
    ("java/lang/Thread", "getId"),
    ("java/lang/Thread", "getState"),
    ("java/lang/Thread", "getStackTrace"),
    ("java/lang/Thread", "getAllStackTraces"),
    ("java/lang/Thread", "setUncaughtExceptionHandler"),
    ("java/lang/Thread", "setDefaultUncaughtExceptionHandler"),
    ("java/lang/Throwable", "addSuppressed"),
    ("java/lang/Throwable", "getSuppressed"),
    ("java/lang/Math", "log10"),
    ("java/lang/Math", "cbrt"),
    ("java/lang/Math", "sinh"),
    ("java/lang/Math", "cosh"),
    ("java/lang/Math", "tanh"),
    ("java/lang/Math", "hypot"),
    ("java/lang/Math", "expm1"),
    ("java/lang/Math", "log1p"),
    ("java/lang/Math", "signum"),
    ("java/lang/Math", "copySign"),
    ("java/lang/Math", "ulp"),
    ("java/io/File", "setWritable"),
    ("java/io/File", "setReadable"),
    ("java/io/File", "setExecutable"),
    ("java/io/File", "canExecute"),
    ("java/io/File", "getTotalSpace"),
    ("java/io/File", "getFreeSpace"),
    ("java/io/File", "getUsableSpace"),
    ("java/io/File", "toPath"),
    ("java/util/Arrays", "copyOf"),
    ("java/util/Arrays", "copyOfRange"),
    ("java/util/Arrays", "deepEquals"),
    ("java/util/Arrays", "deepHashCode"),
    ("java/util/Arrays", "deepToString"),
    ("java/net/InetAddress", "getByAddress"),
    ("java/net/InetAddress", "isReachable"),
    ("java/net/InetAddress", "getCanonicalHostName"),
    ("java/net/DatagramSocket", "bind"),
    ("java/net/DatagramSocket", "connect"),
    ("java/net/DatagramSocket", "isBound"),
    ("java/net/DatagramSocket", "isClosed"),
    ("java/net/DatagramSocket", "isConnected"),
}

# 按签名精确阻断的重载方法（例如 String.replace(CharSequence, CharSequence) 为 JDK 1.5，而 replace(char, char) 为 JDK 1.0）
FORBIDDEN_METHOD_SIGS = {
    ("java/lang/String", "replace", "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Ljava/lang/String;"),
    ("java/lang/String", "getBytes", "(Ljava/nio/charset/Charset;)[B"),
    ("java/lang/String", "<init>", "([BLjava/nio/charset/Charset;)V"),
    ("java/lang/String", "<init>", "([BIILjava/nio/charset/Charset;)V"),
    ("java/net/DatagramPacket", "<init>", "([BILjava/net/SocketAddress;)V"),
    ("java/net/DatagramPacket", "<init>", "([BIILjava/net/SocketAddress;)V"),
    ("java/net/DatagramPacket", "setSocketAddress", "(Ljava/net/SocketAddress;)V"),
    ("java/net/DatagramPacket", "getSocketAddress", "()Ljava/net/SocketAddress;"),
}

TYPE_REF_RE = re.compile(r"L([^;]+);")


def extract_class_names(raw_name):
    """将常量池 Class 名（可能是数组描述符如 [Ljava/lang/String;）展开为内部类名列表。"""
    if raw_name.startswith("["):
        return TYPE_REF_RE.findall(raw_name)
    return [raw_name]


def parse_class_constant_pool(data):
    """解析 .class 文件头与完整常量池，返回 (major, minor, referenced_classes, method_refs)。"""
    if len(data) < 10:
        raise ValueError("class 文件过短")
    magic, minor, major, cp_count = struct.unpack_from(">IHHH", data, 0)
    if magic != 0xCAFEBABE:
        raise ValueError(f"非法魔数 0x{magic:08X}")

    pos = 10
    cp = [None] * cp_count
    idx = 1
    while idx < cp_count:
        if pos >= len(data):
            raise ValueError("常量池意外截断")
        tag = data[pos]
        pos += 1
        if tag == 1:  # CONSTANT_Utf8
            ln, = struct.unpack_from(">H", data, pos)
            pos += 2
            cp[idx] = (tag, data[pos:pos + ln].decode("utf-8", "replace"))
            pos += ln
        elif tag in (3, 4):  # Integer / Float
            cp[idx] = (tag, data[pos:pos + 4])
            pos += 4
        elif tag in (5, 6):  # Long / Double（占 2 个槽位）
            cp[idx] = (tag, data[pos:pos + 8])
            pos += 8
            idx += 1
        elif tag in (7, 8, 16, 19, 20):  # Class / String / MethodType / Module / Package
            ref, = struct.unpack_from(">H", data, pos)
            pos += 2
            cp[idx] = (tag, ref)
        elif tag in (9, 10, 11, 12, 17, 18):  # Fieldref / Methodref / InterfaceMethodref / NameAndType / Dynamic / InvokeDynamic
            a, b = struct.unpack_from(">HH", data, pos)
            pos += 4
            cp[idx] = (tag, a, b)
        elif tag == 15:  # MethodHandle
            pos += 3
            cp[idx] = (tag,)
        else:
            raise ValueError(f"不支持的常量池 tag={tag}")
        idx += 1

    def get_utf8(i):
        entry = cp[i]
        if not entry or entry[0] != 1:
            raise ValueError(f"常量池索引 #{i} 非 Utf8")
        return entry[1]

    def get_class(i):
        entry = cp[i]
        if not entry or entry[0] != 7:
            raise ValueError(f"常量池索引 #{i} 非 Class")
        return get_utf8(entry[1])

    referenced_classes = set()
    method_refs = []

    for entry in cp:
        if not entry:
            continue
        tag = entry[0]
        if tag == 7:  # Class
            for cn in extract_class_names(get_utf8(entry[1])):
                referenced_classes.add(cn)
        elif tag in (9, 10, 11):  # Fieldref / Methodref / InterfaceMethodref
            owner_raw = get_class(entry[1])
            nt = cp[entry[2]]
            mname = get_utf8(nt[1])
            mdesc = get_utf8(nt[2])
            for cn in extract_class_names(owner_raw):
                referenced_classes.add(cn)
            for cn in TYPE_REF_RE.findall(mdesc):
                referenced_classes.add(cn)
            if tag in (10, 11) and not owner_raw.startswith("["):
                method_refs.append((owner_raw, mname, mdesc))

    return major, minor, referenced_classes, method_refs


def check_jar(jar_path, pkg_prefix):
    if not pkg_prefix.endswith("/"):
        pkg_prefix = pkg_prefix + "/"

    errors = []
    class_count = 0

    with zipfile.ZipFile(jar_path, "r") as zf:
        names = sorted(zf.namelist())
        for name in names:
            if name.endswith("/"):
                continue
            if name.startswith("META-INF/"):
                continue
            if (
                pkg_prefix == "vwvc/"
                and name.startswith("shortcuts/")
                and name.endswith(".shortcut")
                and "/" not in name[len("shortcuts/"):]
            ):
                continue
            if not name.endswith(".class"):
                errors.append(f"非法非类文件条目: {name}")
                continue
            if not name.startswith(pkg_prefix):
                errors.append(f"原厂或越界包名污染（期望前缀 {pkg_prefix}）: {name}")
                continue

            class_count += 1
            data = zf.read(name)
            try:
                major, minor, ref_classes, method_refs = parse_class_constant_pool(data)
            except Exception as exc:
                errors.append(f"{name}: 解析失败: {exc}")
                continue

            # 1. 强验 Java 1.4 字节码版本 48.0
            if major != 48 or minor != 0:
                errors.append(f"{name}: 字节码版本非法 major={major} minor={minor}（MH2p J9 必须为 48.0）")

            # 2. 强验 java/* 与 javax/* 类引用在 Foundation 1.1 白名单内
            for cn in sorted(ref_classes):
                if cn.startswith("java/") or cn.startswith("javax/"):
                    if cn not in FP11_ALLOWED_CLASSES:
                        errors.append(f"{name}: 引用了非 Foundation 1.1 类 {cn}")

            # 3. 强验阻断 JDK 1.5+ 方法（如 System.nanoTime / Integer.valueOf / String.contains 等）
            for owner, mname, mdesc in method_refs:
                if not (owner.startswith("java/") or owner.startswith("javax/")):
                    continue
                if (owner, mname) in FORBIDDEN_METHODS:
                    errors.append(f"{name}: 调用了非 Foundation 1.1 方法 {owner}.{mname}:{mdesc}")
                elif (owner, mname, mdesc) in FORBIDDEN_METHOD_SIGS:
                    errors.append(f"{name}: 调用了非 Foundation 1.1 重载方法 {owner}.{mname}:{mdesc}")

    if class_count == 0:
        errors.append("JAR 内未发现任何 .class 文件")

    return class_count, errors


def main():
    parser = argparse.ArgumentParser(description="MH2p IBM J9 (Java 1.4 / Foundation 1.1) JAR 字节码门禁校验")
    parser.add_argument("--pkg", default="vwcn", help="允许的唯一自有包前缀（默认 vwcn，可选 vwpopup / vwvc）")
    parser.add_argument("jar", help="待校验的 JAR 路径")
    args = parser.parse_args()

    class_count, errors = check_jar(args.jar, args.pkg.replace(".", "/").strip("/"))
    if errors:
        print(f"FAIL: {args.jar} ({len(errors)} 项门禁违规):", file=sys.stderr)
        for err in errors:
            print(f"  - {err}", file=sys.stderr)
        sys.exit(1)

    print(f"PASS: {args.jar} ({class_count} classes, all 48.0, Foundation 1.1 clean, pkg={args.pkg}/)")


if __name__ == "__main__":
    main()
