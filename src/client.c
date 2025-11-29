/** @brief Implementação do cliente responsável por enviar requisições ao servidor
 * @details Este módulo realiza: 1. Estabelecimento de conexão com o servidor via socket TCP; 2. Envio de comandos e requisições definidas pelo protocolo da aplicação; 3. Recebimento e interpretação das respostas do servidor; 4. Validação de entradas do usuário antes do envio; 5. Exibição interativa dos resultados retornados, como confirmações, erros e placares; 6. Encerramento seguro da conexão mediante comando do usuário.
 * @details O cliente atua como interface entre o usuário e o servidor, garantindo que as solicitações sejam formatadas corretamente e que as respostas sejam apresentadas de forma clara.
 * @author Vitor Alves Pereira (10410862)
 * @date 28-11-2025
 */


#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>

#define LINE 512

/**
 * @brief Remove o caractere de nova linha ao final da string.
 * @details Esta função verifica se o último caractere da string é '\n' ou '\r'
 *          e substitui por '\0', evitando problemas ao enviar comandos para o servidor.
 * @param s Ponteiro para a string que terá a quebra de linha removida.
 */
void trim_newline(char *s) {
    size_t n = strlen(s);
    if (n>0 && (s[n-1]=='\n' || s[n-1]=='\r')) s[n-1]=0;
}

/**
 * @brief Função principal do cliente de votação.
 * @details Inicializa a conexão TCP com o servidor, envia comandos digitados pelo usuário
 *          e exibe as respostas recebidas. Aceita os comandos:  
 *          - HELLO <VOTER_ID>  
 *          - LIST  
 *          - VOTE <OPÇÃO>  
 *          - SCORE  
 *          - BYE  
 *          A conexão é encerrada quando o comando BYE é enviado ou quando o servidor fecha a conexão.
 *
 * @param argc Número de argumentos da linha de comando.
 * @param argv Argumentos da linha de comando: <host> <porta>.
 * @return Retorna 0 em caso de execução bem-sucedida; caso contrário, retorna 1.
 */
int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, ">> uso: %s <host> <porta>\n", argv[0]);
        return 1;
    }
    const char *host = argv[1];
    int port = atoi(argv[2]);

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) { perror("socket"); return 1; }

    struct sockaddr_in serv;
    serv.sin_family = AF_INET;
    serv.sin_port = htons(port);
    
    if (inet_pton(AF_INET, host, &serv.sin_addr) <= 0) {
        perror("inet_pton");
        return 1;
    }

    if (connect(sock, (struct sockaddr*)&serv, sizeof(serv)) < 0) {
        perror("connect");
        return 1;
    }

    printf(">> conectado ao servidor %s:%d\n", host, port);
    
    char buffer[LINE];
    char input[LINE];

    while (1) {
        printf("\n>> comandos: HELLO <VOTER_ID>, LIST, VOTE <OP>, SCORE, BYE\n> ");

        if (!fgets(input, sizeof(input), stdin)) break;

        trim_newline(input);

        if (strlen(input)==0) continue;

        char out[LINE];
        snprintf(out, sizeof(out), "%s\n", input);
        if (send(sock, out, strlen(out), 0) < 0) { perror("send"); break; }

        ssize_t r = recv(sock, buffer, sizeof(buffer)-1, 0);
        if (r <= 0) {
            printf(">> conexão fechada pelo servidor.\n");
            break;
        }
        buffer[r]=0;
        printf("<< %s", buffer);

        if (strncmp(input, "BYE", 3) == 0) break;
    }

    close(sock);
    return 0;
}
