#include "lobby/commands/allowstart.hpp"

#include "lobby/stk_command.hpp"
#include "lobby/stk_command_context.hpp"
#include "network/protocols/server_lobby.hpp"

#include <parser/argline_parser.hpp>

bool AllowStartCommand::execute(nnwcli::CommandExecutorContext* const ctx, void* const data)
{
    STK_CTX(stk_ctx, ctx);
    auto parser = ctx->get_parser();

    int allow = 1;
    *parser >> allow;
    parser->parse_finish();

    CMD_REQUIRE_PERM(stk_ctx, m_required_perm);

    ServerLobby* const sl = stk_ctx->get_lobby();
    if (!sl)
        return false;

    allow = allow ? 1 : 0;
    sl->setAllowStart(allow != 0);

    ctx->nprintf("allowstart set to %d.", 64, allow);
    ctx->flush();
    return true;
}
