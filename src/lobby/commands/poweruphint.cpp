#include "lobby/commands/poweruphint.hpp"

#include "lobby/stk_command.hpp"
#include "lobby/stk_command_context.hpp"
#include "network/protocols/server_lobby.hpp"
#include "network/server_config.hpp"
#include "race/race_manager.hpp"

#include <parser/argline_parser.hpp>

bool PowerUpHintCommand::execute(nnwcli::CommandExecutorContext* const ctx, void* const data)
{
    STK_CTX(stk_ctx, ctx);
    auto parser = ctx->get_parser();

    int uses = -1;
    *parser >> uses;
    parser->parse_finish();

    CMD_REQUIRE_PERM(stk_ctx, m_required_perm);

    if (RaceManager::get()->getMinorMode() != RaceManager::MINOR_MODE_HIDE_SEEK)
    {
        ctx->write("This command is only for Hide and Seek mode.");
        ctx->flush();
        return false;
    }

    ServerLobby* const lobby = stk_ctx->get_lobby();
    if (!lobby || lobby->getCurrentState() != ServerLobby::WAITING_FOR_START_GAME)
    {
        ctx->write("Hint configuration cannot be changed after the game has started.");
        ctx->flush();
        return false;
    }

    if (uses < 0)
    {
        ctx->write("Specify a non-negative number of hint uses.");
        ctx->flush();
        return false;
    }

    ServerConfig::m_hs_hint_default_uses = uses;
    ctx->nprintf("Default /hint uses set to %d for upcoming rounds.", 256, uses);
    ctx->flush();
    return true;
}
