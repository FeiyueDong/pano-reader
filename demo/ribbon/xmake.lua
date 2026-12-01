local demo_dir = os.scriptdir()
local project_root = os.projectdir()
local project_src = path.join(project_root, "src")

target("pano-ribbon-demo")
    add_rules("qt.widgetapp")
    add_pano_saribbon()
    add_files(path.join(demo_dir, "src/*.cpp"), path.join(demo_dir, "src/*.h"))
    add_files(path.join(project_src, "app/IconManager.cpp"), path.join(project_src, "app/IconManager.h"))
    add_files(path.join(project_src, "settings/ThemeManager.cpp"),
              path.join(project_src, "settings/ThemeManager.h"))
    add_files(path.join(project_root, "resources/resources.qrc"))
    add_includedirs(project_src)
    set_encodings("utf-8")

    local qt_prefix = get_config("qt") or os.getenv("PANO_QT_PREFIX")
    if qt_prefix then
        add_rpathdirs(path.join(qt_prefix, "lib"))
    end
