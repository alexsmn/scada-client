#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

class NodeRef;

// Faceplates (backlog 1205; docs/product/faceplates-via-vds-masters.md, P4):
// a small VDS display the project engineer draws once per object type, whose
// tag addresses are templates over one custom property. The Inspector shows
// the faceplate for the selected object and points it at that object by
// setting the property.

// The folder of the client's public files (synchronised from the Server's
// file store) that holds the faceplates, one per object type.
inline constexpr std::string_view kFaceplatesFolder = "Faceplates";

// The custom property a faceplate's address templates read the object from:
// the name the Designer's Make Template suggests first.
inline constexpr std::string_view kFaceplateParameter = "Device";

// The faceplate for objects of type `type_name` in `faceplates_dir`:
// `<faceplates_dir>/<type_name>.vds`, or nullopt when there is none, or when
// `type_name` is empty or could name a file outside the folder.
std::optional<std::filesystem::path> FindFaceplateFile(
    const std::filesystem::path& faceplates_dir,
    std::string_view type_name);

// What the faceplate's parameter is set to for `node`: the object's alias
// when the address space gives it one, otherwise its node id as stored text
// (`TS.1379`). An address template builds the addresses from it, which the
// client resolves exactly as a schematic's own -- so a faceplate drawn as
// `CONCAT(Prop.Device, ".State")` needs aliases that follow that naming.
std::string FaceplateParameterValue(const NodeRef& node);
