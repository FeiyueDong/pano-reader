function add_pano_saribbon()
    add_rules("pano.saribbon")
    add_frameworks("QtCore", "QtGui", "QtWidgets", "QtSvg")
end

rule("pano.saribbon")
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
        local qt = get_config("qt") or os.getenv("PANO_QT_PREFIX")
        target:data_set("saribbon.install", {header, archive, triplet, root, qt})
        target:add("defines", "SA_RIBBON_BAR_NO_EXPORT", "SA_COLOR_WIDGETS_NO_DLL",
                   "SARIBBON_USE_3RDPARTY_FRAMELESSHELPER=0", {public = true})
        if target:is_plat("windows") then
            target:set("runtimes", config.mode() == "debug" and "MDd" or "MD")
        end
        target:add("includedirs", include_dir, {public = true})
        target:add("links", archive, {public = true})
    end)
    before_build(function (target)
        local install = target:data("saribbon.install")
        if not os.isfile(install[1]) or not os.isfile(install[2]) then
            raise("%s needs the SARibbon v2.9.8 static install (%s).\nExpected %s and %s.\nSee docs/build.md or set SARIBBON_ROOT.",
                  target:name(), install[3], install[1], install[2])
        end
        local stamp = path.join(install[4], "pano-saribbon-install.txt")
        if os.isfile(stamp) then
            local version, triplet, qt = io.readfile(stamp):match("^([^\r\n]+)\r?\n([^\r\n]+)\r?\n([^\r\n]+)")
            local function sdk_dir(dir)
                local normalized = path.normalize(path.absolute(dir, os.projectdir()))
                return target:is_plat("windows") and normalized:lower() or normalized
            end
            if version ~= "2.9.8" or triplet ~= install[3]
                or (install[5] and (not qt or sdk_dir(qt) ~= sdk_dir(install[5]))) then
                raise("%s: SARibbon install %s does not match v2.9.8, %s, or the configured Qt SDK. Rebuild using docs/build.md or set SARIBBON_ROOT.",
                      target:name(), install[4], install[3])
            end
        end
    end)
