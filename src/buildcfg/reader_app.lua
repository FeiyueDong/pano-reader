local project_src = path.join(os.projectdir(), "src")
local resources = path.join(os.projectdir(), "resources")
local qt_prefix = get_config("qt") or os.getenv("PANO_QT_PREFIX")

target("pano-reader")
    add_rules("qt.widgetapp")
    add_files(path.join(project_src, "main.cpp"))
    add_files(path.join(resources, "resources.qrc"))
    if is_plat("windows") then
        add_files(path.join(resources, "branding/pano-icon.rc"))
        add_includedirs(path.join(resources, "branding"))
    end
    add_deps("pano-app")
    -- JKQTCommon links Qt6::Xml; the final executable must carry it as well.
    add_frameworks("QtCore", "QtGui", "QtWidgets", "QtPdf", "QtSvg", "QtXml")
    add_includedirs(project_src)
    set_encodings("utf-8")
    if qt_prefix then
        add_rpathdirs(path.join(qt_prefix, "lib"))
    end
