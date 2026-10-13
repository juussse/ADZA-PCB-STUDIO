// SPDX-License-Identifier: MIT
#include <doctest.h>

#include "layers/LayerClassifier.h"

using namespace adza::layers;

namespace {
LayerFunction byName(const std::string &name, SourceKind k = SourceKind::Gerber)
{
    ClassifierInput in;
    in.fileName = name;
    in.kind = k;
    return classify(in).function;
}
} // namespace

TEST_CASE("Atributo X2 tiene prioridad sobre el nombre")
{
    ClassifierInput in;
    in.fileName = "confuso-F_Mask.gbr";
    in.fileAttributes["FileFunction"] = {"Copper", "L2", "Bot"};
    auto c = classify(in);
    CHECK(c.function == LayerFunction::BottomCopper);
    CHECK(c.confidence == Confidence::High);

    in.fileAttributes["FileFunction"] = {"Profile", "NP"};
    CHECK(classify(in).function == LayerFunction::BoardOutline);
    in.fileAttributes["FileFunction"] = {"Soldermask", "Top"};
    CHECK(classify(in).function == LayerFunction::TopSolderMask);
    in.fileAttributes["FileFunction"] = {"Legend", "Bot"};
    CHECK(classify(in).function == LayerFunction::BottomSilkscreen);
}

TEST_CASE("Nombres de KiCad")
{
    CHECK(byName("placa-F_Cu.gbr") == LayerFunction::TopCopper);
    CHECK(byName("placa-B_Cu.gbr") == LayerFunction::BottomCopper);
    CHECK(byName("placa-F_Mask.gbr") == LayerFunction::TopSolderMask);
    CHECK(byName("placa-B_Mask.gbs") == LayerFunction::BottomSolderMask);
    CHECK(byName("placa-F_Silkscreen.gbr") == LayerFunction::TopSilkscreen);
    CHECK(byName("placa-B_SilkS.gbr") == LayerFunction::BottomSilkscreen);
    CHECK(byName("placa-F_Paste.gbr") == LayerFunction::TopPaste);
    CHECK(byName("placa-Edge_Cuts.gbr") == LayerFunction::BoardOutline);
    CHECK(byName("placa-In1_Cu.gbr") == LayerFunction::InnerCopper);
    CHECK(byName("placa-PTH.drl", SourceKind::Excellon) == LayerFunction::DrillPlated);
    CHECK(byName("placa-NPTH.drl", SourceKind::Excellon) == LayerFunction::DrillNonPlated);
    CHECK(byName("placa.drl", SourceKind::Excellon) == LayerFunction::Drill);
}

TEST_CASE("Extensiones Protel/Altium, EasyEDA y Eagle")
{
    CHECK(byName("Gerber_TopLayer.GTL") == LayerFunction::TopCopper);
    CHECK(byName("Gerber_BottomLayer.GBL") == LayerFunction::BottomCopper);
    CHECK(byName("Gerber_TopSolderMaskLayer.GTS") == LayerFunction::TopSolderMask);
    CHECK(byName("Gerber_BottomSilkscreenLayer.GBO") == LayerFunction::BottomSilkscreen);
    CHECK(byName("Gerber_BoardOutlineLayer.GKO") == LayerFunction::BoardOutline);
    CHECK(byName("proyecto.cmp") == LayerFunction::TopCopper);
    CHECK(byName("proyecto.sol") == LayerFunction::BottomCopper);
    CHECK(byName("proyecto.stc") == LayerFunction::TopSolderMask);
    CHECK(byName("proyecto.plc") == LayerFunction::TopSilkscreen);
    CHECK(byName("proyecto.G2") == LayerFunction::InnerCopper);
}

TEST_CASE("Nombres de Fusion/Eagle CAM y Proteus")
{
    CHECK(byName("copper_top.gbr") == LayerFunction::TopCopper);
    CHECK(byName("copper_bottom.gbr") == LayerFunction::BottomCopper);
    CHECK(byName("soldermask_top.gbr") == LayerFunction::TopSolderMask);
    CHECK(byName("silkscreen_bottom.gbr") == LayerFunction::BottomSilkscreen);
    CHECK(byName("profile.gbr") == LayerFunction::BoardOutline);
    CHECK(byName("Proyecto - CADCAM Top Copper.TXT") == LayerFunction::TopCopper);
    CHECK(byName("Proyecto - CADCAM Bottom Copper.TXT") == LayerFunction::BottomCopper);
    CHECK(byName("Proyecto - CADCAM Top Solder Resist.TXT") == LayerFunction::TopSolderMask);
    CHECK(byName("Proyecto - CADCAM Bottom Silk Screen.TXT") == LayerFunction::BottomSilkscreen);
}

TEST_CASE("Máscara y serigrafía nunca se clasifican como cobre")
{
    // Nombres que contienen palabras de cobre y de máscara a la vez
    CHECK(byName("top_copper_soldermask.gbr") == LayerFunction::TopSolderMask);
    CHECK(byName("bottom_layer_silk.gbr") == LayerFunction::BottomSilkscreen);
}

TEST_CASE("Nombres ambiguos quedan sin asignar")
{
    CHECK(byName("capa1.gbr") == LayerFunction::Unknown);
    CHECK(byName("copper.gbr") == LayerFunction::Unknown); // falta la cara
    CHECK(byName("board_bottom.gbr") == LayerFunction::Unknown);
}

TEST_CASE("Nombre interno %IN como último recurso, con confianza baja")
{
    ClassifierInput in;
    in.fileName = "capa3.gbr";
    in.imageName = "Top Copper";
    auto c = classify(in);
    CHECK(c.function == LayerFunction::TopCopper);
    CHECK(c.confidence == Confidence::Low);
}
