/**
 * @file CApiUserSprites.cpp
 * @brief The C API of projectM-4/user_sprites.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include <projectM-4/user_sprites.h>

using namespace libprojectM::CApi;

uint32_t projectm_sprite_create(projectm_handle instance, const char* type, const char* code)
{
    return CApiGuard(__func__, 0, [&]() -> uint32_t {
        auto* projectMInstance = &Instance(instance);

        return projectMInstance->AddUserSprite(Required(type, "type"), Required(code, "code"));
    });
}
void projectm_sprite_destroy(projectm_handle instance, uint32_t sprite_id)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);

        projectMInstance->DestroyUserSprite(sprite_id);
    });
}
void projectm_sprite_destroy_all(projectm_handle instance)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);

        projectMInstance->DestroyAllUserSprites();
    });
}
uint32_t projectm_sprite_get_sprite_count(projectm_handle instance)
{
    return CApiGuard(__func__, 0, [&]() -> uint32_t {
        auto* projectMInstance = &Instance(instance);

        return projectMInstance->UserSpriteCount();
    });
}
void projectm_sprite_get_sprite_ids(projectm_handle instance, uint32_t* sprite_ids)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);

        auto spriteIdList = projectMInstance->UserSpriteIdentifiers();
        if (!spriteIdList.empty())
        {
            Required(sprite_ids, "sprite_ids");
        }
        for (const auto& spriteId : spriteIdList)
        {
            *sprite_ids = spriteId;
            sprite_ids++;
        }
    });
}
void projectm_sprite_set_max_sprites(projectm_handle instance, uint32_t max_sprites)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);

        projectMInstance->SetUserSpriteLimit(max_sprites);
    });
}
uint32_t projectm_sprite_get_max_sprites(projectm_handle instance)
{
    return CApiGuard(__func__, 0, [&]() -> uint32_t {
        auto* projectMInstance = &Instance(instance);

        return projectMInstance->UserSpriteLimit();
    });
}
double projectm_sprite_get_var(projectm_handle instance, uint32_t sprite_id, const char* var_name)
{
    return CApiGuard(__func__, 0.0, [&]() -> double {
        auto* projectMInstance = &Instance(instance);

        return projectMInstance->UserSpriteGetVariableValue(sprite_id, Required(var_name, "var_name"));
    });
}
void projectm_sprite_set_var(projectm_handle instance, uint32_t sprite_id, const char* var_name, double value)
{
    CApiGuard(__func__, [&] {
        auto* projectMInstance = &Instance(instance);

        projectMInstance->UserSpriteSetVariableValue(sprite_id, Required(var_name, "var_name"), value);
    });
}
