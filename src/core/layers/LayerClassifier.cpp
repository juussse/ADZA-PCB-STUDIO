// SPDX-License-Identifier: MIT
#include "LayerClassifier.h"

#include <algorithm>
#include <cctype>

namespace adza::layers {

namespace {

std::string lower(std::string s)
{
    for (auto &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string baseName(const std::string &path)
{
    auto p = path.find_last_of("/\\");
    return p == std::string::npos ? path : path.substr(p + 1);
}

std::string extensionOf(const std::string &name)
{
    auto p = name.find_last_of('.');
    return p == std::string::npos ? std::string() : lower(name.substr(p + 1));
}

/// Normaliza separadores para buscar palabras: "Gerber_TopLayer-F.Cu" →
/// " gerber toplayer f cu ".
std::string words(const std::string &s)
{
    std::string out = " ";
    for (char c : lower(s))
        out += std::isalnum(static_cast<unsigned char>(c)) ? c : ' ';
    out += ' ';
    return out;
}

bool has(const std::string &hay, const std::string &needle)
{
    return hay.find(needle) != std::string::npos;
}

Classification make(LayerFunction f, Confidence c, std::string why)
{
    return {f, c, std::move(why)};
}

Classification fromX2(const std::vector<std::string> &v)
{
    if (v.empty())
        return {};
    const std::string t = lower(v[0]);
    auto sideArg = [&](size_t idx) { return idx < v.size() ? lower(v[idx]) : std::string(); };
    const std::string why = "Atributo X2 FileFunction";
    if (t == "copper") {
        // Copper,L<n>,Top|Inr|Bot[,tipo]
        const std::string s = sideArg(2);
        if (s == "top")
            return make(LayerFunction::TopCopper, Confidence::High, why);
        if (s == "bot")
            return make(LayerFunction::BottomCopper, Confidence::High, why);
        return make(LayerFunction::InnerCopper, Confidence::High, why);
    }
    if (t == "soldermask")
        return make(sideArg(1) == "bot" ? LayerFunction::BottomSolderMask : LayerFunction::TopSolderMask,
                    Confidence::High, why);
    if (t == "legend")
        return make(sideArg(1) == "bot" ? LayerFunction::BottomSilkscreen : LayerFunction::TopSilkscreen,
                    Confidence::High, why);
    if (t == "paste")
        return make(sideArg(1) == "bot" ? LayerFunction::BottomPaste : LayerFunction::TopPaste,
                    Confidence::High, why);
    if (t == "profile")
        return make(LayerFunction::BoardOutline, Confidence::High, why);
    if (t == "plated")
        return make(LayerFunction::DrillPlated, Confidence::High, why);
    if (t == "nonplated")
        return make(LayerFunction::DrillNonPlated, Confidence::High, why);
    return make(LayerFunction::Other, Confidence::Medium, why + " (" + v[0] + ")");
}

/// Extensiones con significado establecido (Protel/Altium, Eagle).
Classification fromExtension(const std::string &ext)
{
    struct E {
        const char *ext;
        LayerFunction f;
    };
    static const E table[] = {
        {"gtl", LayerFunction::TopCopper},       {"gbl", LayerFunction::BottomCopper},
        {"gts", LayerFunction::TopSolderMask},   {"gbs", LayerFunction::BottomSolderMask},
        {"gto", LayerFunction::TopSilkscreen},   {"gbo", LayerFunction::BottomSilkscreen},
        {"gtp", LayerFunction::TopPaste},        {"gbp", LayerFunction::BottomPaste},
        {"gko", LayerFunction::BoardOutline},    {"gm1", LayerFunction::BoardOutline},
        {"gml", LayerFunction::BoardOutline},    {"gmo", LayerFunction::BoardOutline},
        {"cmp", LayerFunction::TopCopper},       {"sol", LayerFunction::BottomCopper},
        {"stc", LayerFunction::TopSolderMask},   {"sts", LayerFunction::BottomSolderMask},
        {"plc", LayerFunction::TopSilkscreen},   {"pls", LayerFunction::BottomSilkscreen},
        {"crc", LayerFunction::TopPaste},        {"crs", LayerFunction::BottomPaste},
        {"dim", LayerFunction::BoardOutline},    {"gd1", LayerFunction::Other},
        {"gg1", LayerFunction::Other},
    };
    for (const auto &e : table)
        if (ext == e.ext)
            return make(e.f, Confidence::High, std::string("Extensión .") + e.ext);
    if (ext.size() >= 2 && ext[0] == 'g' && std::all_of(ext.begin() + 1, ext.end(), ::isdigit))
        return make(LayerFunction::InnerCopper, Confidence::Medium, "Extensión ." + ext + " (capa interna)");
    return {};
}

enum class SideHint { None, Top, Bottom, Inner };

SideHint sideFromWords(const std::string &w)
{
    // KiCad: f cu / b cu ; Eagle/Fusion: top/bottom ; EasyEDA: toplayer/bottomlayer
    if (has(w, " top") || has(w, " front") || has(w, " f cu") || has(w, " f mask") || has(w, " f silk")
        || has(w, " f paste") || has(w, " comp") || has(w, " component"))
        return SideHint::Top;
    if (has(w, " bottom") || has(w, " bot ") || has(w, " back") || has(w, " b cu") || has(w, " b mask")
        || has(w, " b silk") || has(w, " b paste") || has(w, " solder side"))
        return SideHint::Bottom;
    if (has(w, " in1") || has(w, " in2") || has(w, " inner") || has(w, " mid"))
        return SideHint::Inner;
    return SideHint::None;
}

/// Palabras clave del nombre. El orden importa: máscara, serigrafía, pasta y
/// contorno se comprueban ANTES que cobre para no confundirlas.
Classification fromKeywords(const std::string &text, Confidence conf, const std::string &origin)
{
    const std::string w = words(text);
    const SideHint side = sideFromWords(w);
    auto pick = [&](LayerFunction top, LayerFunction bottom, const char *what) -> Classification {
        if (side == SideHint::Top)
            return make(top, conf, origin + ": " + what + " superior");
        if (side == SideHint::Bottom)
            return make(bottom, conf, origin + ": " + what + " inferior");
        return make(LayerFunction::Unknown, Confidence::Low,
                    origin + ": parece " + what + " pero no se identifica la cara");
    };

    if (has(w, "mask") || has(w, "resist") || has(w, "soldermask") || has(w, " stop"))
        return pick(LayerFunction::TopSolderMask, LayerFunction::BottomSolderMask, "máscara antisoldante");
    if (has(w, "silk") || has(w, "legend") || has(w, "overlay"))
        return pick(LayerFunction::TopSilkscreen, LayerFunction::BottomSilkscreen, "serigrafía");
    if (has(w, "paste") || has(w, "cream"))
        return pick(LayerFunction::TopPaste, LayerFunction::BottomPaste, "pasta de soldadura");
    if (has(w, "edge cuts") || has(w, "edge") || has(w, "outline") || has(w, "profile")
        || has(w, "boardoutline") || has(w, "contour") || has(w, "dimension") || has(w, " gko"))
        return make(LayerFunction::BoardOutline, conf, origin + ": contorno de la placa");
    if (has(w, "drill") && (has(w, "map") || has(w, "drawing") || has(w, "guide")))
        return make(LayerFunction::Other, conf, origin + ": plano de taladros");
    if (has(w, " cu ") || has(w, "copper") || has(w, "toplayer") || has(w, "bottomlayer")
        || has(w, "signal")) {
        if (side == SideHint::Inner)
            return make(LayerFunction::InnerCopper, conf, origin + ": cobre interno");
        if (has(w, "toplayer"))
            return make(LayerFunction::TopCopper, conf, origin + ": cobre superior");
        if (has(w, "bottomlayer"))
            return make(LayerFunction::BottomCopper, conf, origin + ": cobre inferior");
        return pick(LayerFunction::TopCopper, LayerFunction::BottomCopper, "cobre");
    }
    return {};
}

LayerFunction drillFromPlating(int hint)
{
    return hint == 1 ? LayerFunction::DrillPlated
         : hint == 2 ? LayerFunction::DrillNonPlated
                     : LayerFunction::Drill;
}

} // namespace

Classification classify(const ClassifierInput &in)
{
    const std::string base = baseName(in.fileName);
    const std::string w = words(base);

    if (in.kind == SourceKind::Excellon) {
        int hint = in.drillPlatingHint;
        std::string why = "Archivo Excellon";
        if (hint == 0) {
            if (has(w, "npth") || has(w, "non plated") || has(w, "nonplated") || has(w, "unplated"))
                hint = 2;
            else if (has(w, "pth") || has(w, "plated"))
                hint = 1;
            if (hint)
                why += "; metalizado según el nombre";
        } else {
            why += "; metalizado según atributos del archivo";
        }
        return make(drillFromPlating(hint), Confidence::High, why);
    }

    // 1) Atributo X2: la fuente más fiable.
    auto it = in.fileAttributes.find("FileFunction");
    if (it != in.fileAttributes.end()) {
        auto c = fromX2(it->second);
        if (c.function != LayerFunction::Unknown)
            return c;
    }
    // 2) Extensión con significado establecido.
    auto c = fromExtension(extensionOf(base));
    if (c.function != LayerFunction::Unknown)
        return c;
    // 3) Palabras clave del nombre (KiCad, Fusion/Eagle CAM, EasyEDA, Proteus…)
    std::string stem = base;
    auto dot = stem.find_last_of('.');
    if (dot != std::string::npos)
        stem = stem.substr(0, dot);
    c = fromKeywords(stem + " " + extensionOf(base), Confidence::Medium, "Nombre de archivo");
    if (c.function != LayerFunction::Unknown)
        return c;
    // 4) Nombre de imagen/capa interno (%IN/%LN, obsoleto).
    if (!in.imageName.empty()) {
        auto c2 = fromKeywords(in.imageName, Confidence::Low, "Nombre interno (%IN/%LN)");
        if (c2.function != LayerFunction::Unknown)
            return c2;
    }
    if (c.confidence == Confidence::Low)
        return c; // devuelve la explicación parcial (p. ej. cara desconocida)
    return make(LayerFunction::Unknown, Confidence::None,
                "No se pudo determinar la función: asígnela manualmente");
}

const char *displayName(LayerFunction f)
{
    switch (f) {
    case LayerFunction::Unknown: return "Sin asignar";
    case LayerFunction::TopCopper: return "Cobre superior";
    case LayerFunction::BottomCopper: return "Cobre inferior";
    case LayerFunction::InnerCopper: return "Cobre interno";
    case LayerFunction::TopSolderMask: return "Máscara superior";
    case LayerFunction::BottomSolderMask: return "Máscara inferior";
    case LayerFunction::TopSilkscreen: return "Serigrafía superior";
    case LayerFunction::BottomSilkscreen: return "Serigrafía inferior";
    case LayerFunction::TopPaste: return "Pasta superior";
    case LayerFunction::BottomPaste: return "Pasta inferior";
    case LayerFunction::BoardOutline: return "Contorno de placa";
    case LayerFunction::Drill: return "Taladros";
    case LayerFunction::DrillPlated: return "Taladros metalizados";
    case LayerFunction::DrillNonPlated: return "Taladros no metalizados";
    case LayerFunction::Other: return "Auxiliar";
    }
    return "?";
}

std::vector<LayerFunction> allFunctions()
{
    return {LayerFunction::Unknown,          LayerFunction::TopCopper,       LayerFunction::BottomCopper,
            LayerFunction::InnerCopper,      LayerFunction::TopSolderMask,   LayerFunction::BottomSolderMask,
            LayerFunction::TopSilkscreen,    LayerFunction::BottomSilkscreen, LayerFunction::TopPaste,
            LayerFunction::BottomPaste,      LayerFunction::BoardOutline,    LayerFunction::Drill,
            LayerFunction::DrillPlated,      LayerFunction::DrillNonPlated,  LayerFunction::Other};
}

Side sideOf(LayerFunction f)
{
    switch (f) {
    case LayerFunction::TopCopper:
    case LayerFunction::TopSolderMask:
    case LayerFunction::TopSilkscreen:
    case LayerFunction::TopPaste:
        return Side::Top;
    case LayerFunction::BottomCopper:
    case LayerFunction::BottomSolderMask:
    case LayerFunction::BottomSilkscreen:
    case LayerFunction::BottomPaste:
        return Side::Bottom;
    case LayerFunction::InnerCopper:
        return Side::Inner;
    default:
        return Side::None;
    }
}

bool isCopper(LayerFunction f)
{
    return f == LayerFunction::TopCopper || f == LayerFunction::BottomCopper || f == LayerFunction::InnerCopper;
}

bool isDrill(LayerFunction f)
{
    return f == LayerFunction::Drill || f == LayerFunction::DrillPlated || f == LayerFunction::DrillNonPlated;
}

const char *confidenceName(Confidence c)
{
    switch (c) {
    case Confidence::None: return "ninguna";
    case Confidence::Low: return "baja";
    case Confidence::Medium: return "media";
    case Confidence::High: return "alta";
    }
    return "?";
}

} // namespace adza::layers
