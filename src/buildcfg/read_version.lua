function main(file)
    local text = try {function ()
        return io.readfile(file, {encoding = "binary"})
    end}
    if not text then
        io.stderr:write("Cannot read VERSION: " .. file .. "\n")
        os.exit(1)
    end
    local version = text:gsub("\r?\n$", "")
    local major, minor, patch = version:match("^([0-9]+)%.([0-9]+)%.([0-9]+)$")
    local function canonical(segment)
        return #segment == 1 or segment:sub(1, 1) ~= "0"
    end
    if not major or not canonical(major) or not canonical(minor) or not canonical(patch) then
        io.stderr:write("VERSION must contain one MAJOR.MINOR.PATCH version.\n")
        os.exit(1)
    end
    print(version)
end
