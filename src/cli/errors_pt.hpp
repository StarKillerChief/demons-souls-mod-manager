// SPDX-License-Identifier: MIT
// The command line's errors in plain PT-BR (--pt). By code name, so the core stays English only; the sentences follow the
// window's (assets/lang/pt-BR.json) without its buttons. A code with no sentence here prints the core's English one.
#pragma once
#include <map>
#include <string>

namespace desmm_cli {

inline std::string error_pt(const std::string& code, const std::string& subject) {
    static const std::map<std::string, std::string> t = {
        {"invalid_argument", "O comando não foi entendido. Veja desmm --help."},
        {"io_error", "Não consegui ler ou gravar \"{0}\"."},
        {"not_found", "Não achei \"{0}\"."},
        {"already_exists", "Já existe um mod com esse nome na pasta mods. Use --replace ou desinstale o antigo antes."},
        {"game_running", "O Soulbrandt está aberto. Feche o jogo e tente de novo."},
        {"unsupported", "O Mod Manager não consegue abrir este tipo de arquivo. Use um .zip, .7z ou .rar."},
        {"invalid_mod_name", "Esse nome não funciona como nome de pasta no Windows."},
        {"variant_required", "Este arquivo tem mais de uma variação. Escolha uma com --variant."},
        {"variant_invalid", "Essa variação não existe neste arquivo."},
        {"state_corrupt", "O arquivo de registros do Mod Manager está danificado e não foi alterado."},
        {"soulbrandt_not_found", "Não achei o Soulbrandt. Aponte a pasta dele com --program."},
        {"profile_active", "Um perfil de mods (soulbrandt.me3) decide o que fica ligado, então essa mudança não faria nada."},
        {"archive.unreadable", "Não consegui ler este arquivo."},
        {"archive.not_zip", "Este arquivo não é um .zip de verdade. Baixe o mod de novo."},
        {"archive.corrupt", "Este arquivo parece incompleto ou danificado. Baixe de novo."},
        {"archive.unsafe_path", "Este arquivo tenta escrever fora da pasta do mod, então foi recusado. Nada foi instalado."},
        {"archive.encrypted", "O arquivo tem senha. Envie um arquivo sem senha."},
        {"convert.mismatch", "O arquivo do seu jogo não é a versão para a qual este mod foi feito. Nada foi instalado."},
        {"convert.damaged", "O download deste mod está com defeito ou não é o que o Mod Manager esperava, então nada foi instalado. Baixe de novo."},
        {"cancelled", "Cancelado."},
        {"internal", "Algo deu errado dentro do Mod Manager."},
        {"archive.too_many_entries", "Este arquivo é grande demais para ser um mod seguro. Nada foi instalado."},
        {"archive.entry_too_large", "Este arquivo é grande demais para ser um mod seguro. Nada foi instalado."},
        {"archive.too_large", "Este arquivo é grande demais para ser um mod seguro. Nada foi instalado."},
        {"archive.compression_bomb", "Este arquivo é grande demais para ser um mod seguro. Nada foi instalado."},
        {"archive.symlink", "Este arquivo tem um tipo de item que não é seguro. Nada foi instalado."},
        {"archive.special_file", "Este arquivo tem um tipo de item que não é seguro. Nada foi instalado."},
        {"archive.unsupported_compression", "Este arquivo usa uma compressão que o Mod Manager não entende. Compacte de novo com a configuração normal."},
        {"archive.duplicate_entry", "Este arquivo traz o mesmo item duas vezes. Peça ao autor um arquivo corrigido."},
        {"archive.needs_memory", "Não há memória livre suficiente para abrir este arquivo. Feche outros programas e tente de novo."},
        {"archive.multi_volume", "Este arquivo é uma parte de um arquivo dividido. Junte e descompacte as partes antes."},
        {"net.insecure_url", "Só endereços seguros (https) são aceitos."},
        {"net.error", "Não consegui falar com a internet. Veja a conexão e tente de novo."},
        {"net.http_status", "O servidor recusou o pedido. Tente de novo mais tarde."},
        {"net.hash_mismatch", "O arquivo baixado não bate com o que foi anunciado, então foi descartado. Tente de novo."},
        {"net.hash_required", "Falta o código de conferência deste arquivo. Use --allow-unverified se confiar na origem."},
        {"net.size_mismatch", "O arquivo que chegou não tem o tamanho anunciado, então foi descartado. Tente de novo."},
        {"github.release_not_found", "Não achei essa versão do mod no GitHub."},
        {"github.asset_not_found", "Não achei esse arquivo na versão do GitHub."},
        {"nexus.not_available", "O Nexus não está disponível aqui."},
        {"nexus.sign_in_required", "O Nexus pede a sua chave."},
        {"nexus.needs_website", "Com conta gratuita, este arquivo só é liberado pela página do mod no Nexus."},
        {"nexus.rate_limited", "O Nexus pediu uma pausa. Tente de novo daqui a pouco."},
        {"nexus.link_expired", "O link do Nexus venceu. Clique no botão de download na página de novo."},
        {"nexus.bad_answer", "O Nexus respondeu algo que o Mod Manager não entendeu. Tente de novo."},
        {"restore.not_found", "Não achei esse ponto de restauração."},
        {"restore.source_missing", "Faltam arquivos guardados para voltar a esse ponto. Nada foi alterado."},
        {"generated.failed", "Não deu para montar o mod com os arquivos do seu jogo. O seu jogo não foi alterado."},
        {"generated.game_files_missing", "Este mod é montado a partir do seu jogo, e o Mod Manager ainda não sabe onde ele está. Aponte com --game."},
    };
    auto it = t.find(code);
    if (it == t.end()) return {};
    std::string s = it->second;
    if (const size_t at = s.find("{0}"); at != std::string::npos) s.replace(at, 3, subject);
    return s;
}

}  // namespace desmm_cli
