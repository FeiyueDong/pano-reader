local project_src = path.join(os.projectdir(), "src")
local qt_prefix = get_config("qt") or os.getenv("PANO_QT_PREFIX")
local jkqt_root = os.getenv("JKQT_ROOT") or path.join(os.projectdir(), "build/deps/jkqt/usr")
local miniz_root = path.join(os.projectdir(), "third_party/miniz")
local md4c_root = os.getenv("MD4C_ROOT")
-- JKQTMathText / JKQTCommon use the same decorated library names on Linux and
-- Windows.  Override the names for a differently configured local build.
local jkqt_math_lib = os.getenv("JKQT_MATHTEXT_LIB") or "JKQTMathText6_RelWithDebInfo"
local jkqt_common_lib = os.getenv("JKQT_COMMON_LIB") or "JKQTCommon6_RelWithDebInfo"

target("pano-note")
    add_rules("qt.static")
    add_files(path.join(project_src, "note/*.cpp"))
    add_files(path.join(project_src, "note/*.h"))
    -- Vendored miniz 3.1.0 provides deterministic, cross-platform ZIP writing
    -- without an external zip executable or a Windows-only runtime DLL.
    add_files(path.join(miniz_root, "*.c"))
    add_frameworks("QtCore", "QtGui", "QtWidgets")
    add_deps("pano-common")
    -- MarkdownRenderer.cpp includes md4c-html.h directly, so the package must
    -- be visible while compiling this static library, not only in the app.
    add_includedirs(project_src)
    add_includedirs(miniz_root)
    if md4c_root then
        add_includedirs(path.join(md4c_root, "include"))
        add_linkdirs(path.join(md4c_root, "lib"))
    end
    add_includedirs(path.join(jkqt_root, "include"))
    add_linkdirs(path.join(jkqt_root, "lib"))
    add_links(jkqt_math_lib, jkqt_common_lib, "md4c-html", "md4c")
    if qt_prefix then
        add_rpathdirs(path.join(qt_prefix, "lib"))
    end
    add_rpathdirs(path.join(jkqt_root, "lib"))
    set_encodings("utf-8")
