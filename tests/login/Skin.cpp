#include "solar/network/login/ClientData.h"
#include "solar/network/login/LoginSkin.h"

#include "Core/Json/Json.h"
#include "Core/Utility/BinaryStream.h"
#include "Network/Crypto/Base64.h"
#include "Network/JsonText.h"
#include "Protocol/Packets/PlayerSkinPacket.h"

#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {

void check(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <class Action> void rejects(Action action, const char *message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    check(rejected, message);
}

std::string decode(const std::string &encoded) {
    std::string value;
    check(Base64::decode(encoded, value), "An appearance field is not valid Base64");
    return value;
}

ClientData staleAppearance() {
    ClientData data;
    data.mSkinColor = "#123456";
    data.mProfileHash = "old-profile";
    data.mPlayFabId = "old-marketplace";
    data.mAnimatedImageDataJson = "[{\"Frames\":4}]";
    data.mSkinAnimationData = Base64::encode("old-animation");
    data.mPersonaPiecesJson = "[{\"PieceId\":\"old\"}]";
    data.mPieceTintColorsJson = "[{\"PieceType\":\"old\"}]";
    data.mPersonaSkin = data.mPremiumSkin = data.mTrustedSkin = data.mOverrideSkin = true;
    data.mSkinGeometryVersion = Base64::encode("old-version");
    data.mCapeData = Base64::encode("old-cape");
    data.mCapeId = "old-cape-id";
    data.mCapeImageWidth = data.mCapeImageHeight = 99;
    data.mCapeOnClassicSkin = true;
    return data;
}

void cleanFlags(const ClientData &data) {
    check(data.mSkinColor == "#b37b62", "Classic skin colour must be explicit");
    check(data.mProfileHash.empty() && data.mPlayFabId.empty(), "Previous skin identities leaked");
    check(data.mAnimatedImageDataJson == "[]" && data.mSkinAnimationData.empty(), "Previous animations leaked");
    check(data.mPersonaPiecesJson == "[]" && data.mPieceTintColorsJson == "[]", "Persona pieces leaked");
    check(!data.mPersonaSkin && !data.mPremiumSkin && !data.mTrustedSkin && !data.mOverrideSkin,
          "Classic login flags retained the previous appearance");
}

void placeholder() {
    ClientData data;
    data.mDeviceId = "device-preserved";
    solar::applyClassicSkin(data);
    cleanFlags(data);
    check(data.mSkinImageWidth == 64 && data.mSkinImageHeight == 64, "Placeholder is not 64x64");
    check(decode(data.mSkinData) == std::string(64 * 64 * 4, '\xff'), "Placeholder pixels are not opaque white");
    check(data.mSkinId == "c18e65aa-7b21-4637-9b63-8ad63622ef01.Custom", "Classic identity is unstable");
    const auto id = data.mSkinId;
    solar::applyClassicSkin(data);
    check(data.mSkinId == id && data.mDeviceId == "device-preserved", "Normalization changed unrelated identity");
    ClientConnectionRequest::applyClientDefaults(data, "127.0.0.1:19132", "Fixture", "1.26.52");
    const auto claims = json::parse(ClientConnectionRequest::toJson(data));
    check(claims && claims->get("PlayFabId") == nullptr, "A classic login generated a marketplace identity");
    check(claims->get("ProfileHash") && claims->get("ProfileHash")->string().empty(), "Empty ProfileHash was omitted");
    check(decode(data.mSkinGeometryVersion) == "0.0.0", "Placeholder geometry version is wrong");
}

void customMetadata() {
    const std::string pixels(64 * 64 * 4, '\x07');
    const std::string cape(64 * 32 * 4, '\x09');
    const std::string model =
        R"({"format_version":"1.12.0","minecraft:geometry":[{"description":{"identifier":"geometry.fixture"}}]})";
    const auto skin = solar::buildCustomSkin(pixels, cape, model, "slim", "1.12.0");
    ClientData data = staleAppearance();
    solar::applyCustomSkin(data, skin);
    cleanFlags(data);
    check(decode(data.mSkinData) == pixels && data.mSkinImageWidth == 64 && data.mSkinImageHeight == 64,
          "Custom texture or dimensions changed");
    check(decode(data.mCapeData) == cape && data.mCapeImageWidth == 64 && data.mCapeImageHeight == 32,
          "Replacement cape metadata did not follow the pixels");
    check(data.mCapeOnClassicSkin && data.mCapeId.rfind("cape:", 0) == 0, "Cape identity is missing");
    check(data.mCapeId == "cape:96e3c3a774949f8ab9c2f651c81e5d5c40fb764db726648a5f4ffa873fd5ff8f",
          "Cape identity did not hash little-endian dimensions followed by RGBA pixels");
    check(decode(data.mSkinGeometry) == model && decode(data.mSkinGeometryVersion) == "1.12.0",
          "Custom geometry version did not replace the old model version");
    check(decode(data.mSkinResourcePatch) == R"({"geometry":{"default":"geometry.fixture"}})",
          "Custom model selection is wrong");
    check(solar::buildCustomSkin(pixels, {}, {}, "slim").id == solar::buildCustomSkin(pixels, {}, {}, "slim").id,
          "Identical custom skins received different identities");
    check(solar::buildCustomSkin(pixels, {}, {}, "slim").id !=
              solar::buildCustomSkin(std::string(pixels.size(), '\x08'), {}, {}, "slim").id,
          "Different custom skins share an identity");
    const auto id = data.mSkinId;
    const auto capeId = data.mCapeId;
    solar::applyClassicSkin(data);
    check(data.mSkinId == id && data.mCapeId == capeId, "Final login normalization changed the selected skin");
    solar::applyCustomSkin(data, solar::buildCustomSkin(pixels, {}, {}, "wide"));
    check(data.mCapeData.empty() && data.mCapeId.empty() && !data.mCapeOnClassicSkin && data.mCapeImageWidth == 0 &&
              data.mCapeImageHeight == 0,
          "Removing a cape left stale image metadata");
    const auto slim = solar::buildCustomSkin(pixels, {}, {}, "slim");
    check(slim.geometryName == "geometry.humanoid.customSlim", "Slim skin selected the wide default geometry");
}

void validateImages() {
    rejects(
        [] {
            solar::skinDimensions(1);
        },
        "Truncated texture bytes were accepted");
    rejects(
        [] {
            solar::buildCustomSkin({}, {}, {}, "wide");
        },
        "An empty imported texture was accepted");
    rejects(
        [] {
            solar::buildCustomSkin(std::string(64 * 64 * 4 - 1, 'x'), {}, {}, "wide");
        },
        "Custom texture length was guessed");
    ClientData data;
    data.mSkinData = Base64::encode(std::string(64 * 64 * 4, '\x01'));
    data.mSkinImageWidth = 64;
    data.mSkinImageHeight = 32;
    rejects(
        [&] {
            solar::applyClassicSkin(data);
        },
        "Declared texture dimensions did not match its pixels");
    const auto pixels = std::string(64 * 64 * 4, '\x01');
    for (const auto &[width, height] :
         {std::pair{64, 32}, std::pair{128, 64}, std::pair{256, 128}, std::pair{1024, 512}}) {
        const auto skin = solar::buildCustomSkin(pixels, std::string(width * height * 4, '\x09'), {}, "wide");
        check(skin.capeWidth == width && skin.capeHeight == height, "Supported cape dimensions were lost");
    }
    const auto invalidCape = solar::buildCustomSkin(pixels, "invalid", {}, "wide");
    check(invalidCape.capeData.empty() && invalidCape.capeWidth == 0 && invalidCape.capeHeight == 0,
          "An invalid cape did not degrade to no cape");
}

void legacyAndLargeImages() {
    std::string legacy(64 * 32 * 4, '\0');
    legacy.replace((20 * 64 + 4) * 4, 4, "\x01\x02\x03\xff", 4);
    const auto expanded = solar::buildCustomSkin(legacy, {}, {}, "wide");
    check(expanded.width == 64 && expanded.height == 64, "Legacy skin was not expanded to a square");
    check(expanded.skinData.substr((52 * 64 + 23) * 4, 4) == std::string("\x01\x02\x03\xff", 4),
          "Legacy left leg was not mirrored face by face");
    check(expanded.skinData.substr((63 * 64 + 63) * 4, 4) == std::string(4, '\0'),
          "Legacy overlay was filled with opaque pixels");
    const auto large = solar::buildCustomSkin(std::string(256 * 256 * 4, '\x05'), {}, {}, "wide");
    check(large.width == 128 && large.height == 128 && large.skinData == std::string(128 * 128 * 4, '\x05'),
          "Large classic skin was not reduced to the supported upload size");
}

void selectedSkinAndUpdates() {
    auto data = staleAppearance();
    data.mPersonaSkin = false;
    data.mSkinId = "selected-pack.Selected";
    data.mSkinData = Base64::encode(std::string(64 * 64 * 4, '\x02'));
    data.mSkinImageWidth = data.mSkinImageHeight = 64;
    data.mArmSize = "slim";
    data.mSkinGeometry = Base64::encode(solar::defaultSkinGeometry());
    data.mSkinGeometryVersion = Base64::encode("1.12.0");
    data.mSkinResourcePatch = Base64::encode(solar::skinResourcePatch("geometry.humanoid.customSlim"));
    solar::applyClassicSkin(data);
    cleanFlags(data);
    check(data.mSkinId == "selected-pack.Selected" && decode(data.mSkinGeometryVersion) == "1.12.0",
          "A selected classic model lost its stable identity or engine version");
    check(data.mCapeId.empty() && !data.mCapeOnClassicSkin, "An invalid incoming cape retained its identity");
    SerializedSkin source;
    source.mSkinId = data.mSkinId;
    source.mSkinData = {64, 64, decode(data.mSkinData)};
    source.mGeometryData = decode(data.mSkinGeometry);
    source.mGeometryDataEngineVersion = "1.12.0";
    source.mSkinResourcePatch = decode(data.mSkinResourcePatch);
    source.mArmsWide = false;
    source.mCapeData = {64, 32, std::string(64 * 32 * 4, '\x09')};
    source.mProfileHash = "old";
    source.mAnimationData = "old";
    source.mAnimations.resize(1);
    source.mPremium = true;
    const auto skin = solar::classicSkinForUpdate(source);
    check(skin.mSkinId == data.mSkinId && skin.mArmsWide == false && skin.mGeometryDataEngineVersion == "1.12.0",
          "An in-game update changed model identity");
    check(skin.mFullSkinId == skin.mSkinId + "_" + skin.mCapeId && !skin.mCapeId.empty(),
          "Full skin identity does not include the cape");
    check(skin.mAnimations.empty() && skin.mAnimationData.empty() &&
              skin.mProfileHash.empty() && !skin.mTrusted && !skin.mPremium && !skin.mPersona &&
              !skin.mOverridingPlayerAppearance && skin.mPrimaryUser && skin.mColorArgb == 0,
          "In-game appearance retained unrelated metadata");
    PlayerSkinPacket packet;
    packet.mSkin = skin;
    packet.mClientAuthored = true;
    BinaryStream encoded;
    const BlockDefinitionRegistry blocks;
    const ItemDefinitionRegistry items;
    const PacketCodecContext codec(blocks, items);
    packet.write(encoded, codec);
    ReadOnlyBinaryStream reader(encoded.getBuffer());
    reader.getUuid();
    check(reader.getString() == skin.mSkinId, "Update skin ID is misplaced");
    check(reader.getString() == skin.mSkinResourcePatch, "Update resource patch is misplaced");
    reader.getLInt();
    reader.getLInt();
    reader.getByteArray();
    check(reader.getUnsignedVarInt() == 0, "Update encoded unexpected animations");
    reader.getLInt();
    reader.getLInt();
    reader.getByteArray();
    for (int index = 0; index < 5; ++index) {
        reader.getString();
    }
    reader.getByte();
    check(reader.getLInt() == 0, "Update colour is not the classic packet default");
    check(reader.getUnsignedVarInt() == 0 && reader.getUnsignedVarInt() == 0, "Update encoded persona pieces");
    check(!reader.getBool() && !reader.getBool() && !reader.getBool() && reader.getBool() && !reader.getBool(),
          "Update boolean flags are not classic defaults");
    check(reader.getString().empty(), "Client-authored update did not leave the trust string empty");
    check(reader.getString().empty(), "Update profile hash is not empty");
    reader.getString();
    reader.getString();
    check(reader.feof(), "PlayerSkin appended a legacy trust byte");
}

void personaAppearance() {
    auto data = staleAppearance();
    data.mSkinId = "persona-fixture";
    data.mSkinData = Base64::encode(std::string(256 * 256 * 4, '\x07'));
    data.mSkinImageWidth = data.mSkinImageHeight = 256;
    data.mSkinGeometry =
        Base64::encode(R"({"minecraft:geometry":[{"description":{"identifier":"geometry.persona-fixture"}}]})");
    data.mSkinResourcePatch = Base64::encode(solar::skinResourcePatch("geometry.persona-fixture"));
    data.mSkinGeometryVersion = Base64::encode("1.14.0");
    data.mArmSize = "wide";
    const auto before = ClientConnectionRequest::toJson(data);
    solar::applyClassicSkin(data);
    check(ClientConnectionRequest::toJson(data) == before, "Persona login appearance was converted to a classic skin");

    SerializedSkin source;
    source.mPersona = true;
    source.mSkinId = data.mSkinId;
    source.mSkinData = {256, 256, decode(data.mSkinData)};
    source.mGeometryData = decode(data.mSkinGeometry);
    source.mGeometryDataEngineVersion = "1.14.0";
    source.mSkinResourcePatch = decode(data.mSkinResourcePatch);
    source.mProfileHash = "persona-profile";
    source.mAnimations.resize(1);
    source.mAnimations.front().mFrames = 2;
    source.mPersonaPieces.resize(1);
    source.mPersonaPieces.front().mId = "persona-body";
    source.mTintColors.push_back({"persona_hair", {0x123456}});
    const auto update = solar::classicSkinForUpdate(source);
    check(update.mPersona && update.mSkinId == source.mSkinId && update.mSkinData.mWidth == 256 &&
              update.mSkinData.mHeight == 256 && update.mSkinData.mData == source.mSkinData.mData &&
              update.mGeometryData == source.mGeometryData && update.mSkinResourcePatch == source.mSkinResourcePatch &&
              update.mGeometryDataEngineVersion == "1.14.0" && update.mProfileHash == "persona-profile" &&
              update.mAnimations.size() == 1 && update.mAnimations.front().mFrames == 2 &&
              update.mPersonaPieces.size() == 1 && update.mPersonaPieces.front().mId == "persona-body" &&
              update.mTintColors.size() == 1 &&
              update.mTintColors.front().mColors == source.mTintColors.front().mColors,
          "Persona skin update lost its matching atlas, model or appearance metadata");
}

void replayClientData(const char *inputPath, const char *outputPath) {
    std::ifstream input(inputPath, std::ios::binary);
    check(input.good(), "Cannot open captured client data");
    const std::string original((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    auto data = solar::readClientData("e30." + Base64::encode(original) + ".AA");
    solar::applyClassicSkin(data);
    ClientConnectionRequest::applyClientDefaults(data, "127.0.0.1:19134", "Fixture", "1.26.52");
    const auto forwarded = ClientConnectionRequest::toJson(data);
    if (data.mPersonaSkin) {
        for (const auto *field : {"AnimatedImageData",
                                  "ArmSize",
                                  "CapeData",
                                  "CapeId",
                                  "CapeImageHeight",
                                  "CapeImageWidth",
                                  "CapeOnClassicSkin",
                                  "OverrideSkin",
                                  "PersonaPieces",
                                  "PersonaSkin",
                                  "PieceTintColors",
                                  "PremiumSkin",
                                  "ProfileHash",
                                  "SkinAnimationData",
                                  "SkinColor",
                                  "SkinData",
                                  "SkinGeometryData",
                                  "SkinGeometryDataEngineVersion",
                                  "SkinId",
                                  "SkinImageHeight",
                                  "SkinImageWidth",
                                  "SkinResourcePatch",
                                  "TrustedSkin"}) {
            std::string before;
            std::string after;
            const bool presentBefore = JsonText::findMember(original, field, false, before);
            const bool presentAfter = JsonText::findMember(forwarded, field, false, after);
            check(presentBefore && presentAfter && before == after, field);
        }
    }
    std::ofstream output(outputPath, std::ios::binary);
    check(output.good(), "Cannot write replayed client data");
    output << forwarded;
    check(output.good(), "Failed to write replayed client data");
    std::cout << "Captured login replay passed through parsing, skin preparation, defaults and serialization\n";
}

}

int main(int argc, char **argv) {
    try {
        placeholder();
        customMetadata();
        validateImages();
        legacyAndLargeImages();
        selectedSkinAndUpdates();
        personaAppearance();
        if (argc == 3) {
            replayClientData(argv[1], argv[2]);
        }
        std::cout << "Skin login, cape metadata, identity, image validation and packet regression checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
