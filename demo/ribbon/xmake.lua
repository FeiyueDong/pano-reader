local demo_dir = os.scriptdir()
local project_root = os.projectdir()
local project_src = path.join(project_root, "src")

target("pano-ribbon-demo")
    add_rules("qt.widgetapp")
    add_files(path.join(demo_dir, "src/*.cpp"), path.join(demo_dir, "src/*.h"))
    add_files(path.join(project_src, "app/IconManager.cpp"), path.join(project_src, "app/IconManager.h"))
    add_files(path.join(project_src, "settings/ThemeManager.cpp"),
              path.join(project_src, "settings/ThemeManager.h"))
    add_files(path.join(project_root, "resources/resources.qrc"))
    add_includedirs(project_src)
    add_frameworks("QtCore", "QtGui", "QtWidgets", "QtSvg")
    add_defines("SA_RIBBON_BAR_NO_EXPORT", "SA_COLOR_WIDGETS_NO_DLL",
                "SARIBBON_USE_3RDPARTY_FRAMELESSHELPER=0")
    set_encodings("utf-8")

    if is_plat("windows") then
        set_runtimes(is_mode("debug") and "MDd" or "MD")
    end

    local qt_prefix = get_config("qt") or os.getenv("PANO_QT_PREFIX")
    if qt_prefix then
        add_rpathdirs(path.join(qt_prefix, "lib"))
    end

    on_load(function (target)
        import("core.project.config")
        local triplet = target:plat() .. "-" .. target:arch() .. "-" .. config.mode()
        local root = os.getenv("SARIBBON_ROOT")
            or path.join(os.projectdir(), "build/deps/saribbon", triplet, "install")
        root = path.absolute(root, os.projectdir())
        local name = "SARibbonBar" .. (config.mode() == "debug" and "d" or "")
        local include_dir = path.join(root, "include/SARibbonBar")
        local header = path.join(include_dir, "SARibbonMainWindow.h")
        local archive_name = target:is_plat("windows") and (name .. ".lib") or ("lib" .. name .. ".a")
        local archive = path.join(root, "lib", archive_name)
        local missing = {}
        for _, file in ipairs({header, archive}) do
            if not os.isfile(file) then
                table.insert(missing, file)
            end
        end
        if #missing > 0 then
            raise("pano-ribbon-demo needs the SARibbon v2.9.8 static install (%s).\n" ..
                  "Missing: %s\nSee demo/ribbon/README.md or set SARIBBON_ROOT to the matching install prefix.",
                  triplet, table.concat(missing, ", "))
        end
        target:add("includedirs", include_dir)
        target:add("links", archive)
    end)
