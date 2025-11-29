/** @brief Implementação do servidor responsável por processar e retornar as requisições do cliente
 * @details Fornece os seguintes serviços: 1. Gerenciamento de conexões via socket TCP; 2. Recebimento e contabilização dos votos; 3. Garantia de voto único; 4. Fornecimento do placar parcial e final; 5. Encerramento da votação sob o comando admin.
 * @author Vitor Alves Pereira (10410862)
 * @date 28-11-2025
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdarg.h>
#include <errno.h>
#include <pthread.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <arpa/inet.h>
#include <signal.h>
#include <time.h>

#define _POSIX_C_SOURCE 200809L
#define MAX_CLIENTS 256
#define LINE_BUF 512
#define LOGFILE "./log/eleicao.log"
#define RESULTFILE "./out/resultado_final.txt"

/** @brief Estrutura que representa o nó da lista encadeada de eleitores que já votaram
 *  @details Cada nó armazena o ID de um eleitor e aponta para o próximo
 *           eleitor registrado. Essa lista é usada para garantir voto único
 */
typedef struct VoterNode {
    char *id;
    struct VoterNode *next;
} VoterNode;

/** @brief Estrutura que representa um cliente conectado ao servidor
 *  @details Armazena o socket do cliente e um indicador se a conexão está ativa.
 */
typedef struct {
    int sock;
    int alive;
} ClientEntry;

char **options = NULL;
int opt_count = 0;
int *counts = NULL;

VoterNode *voters_head = NULL;
pthread_mutex_t voters_mtx = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t counts_mtx = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t clients_mtx = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t log_mtx = PTHREAD_MUTEX_INITIALIZER;

ClientEntry clients[MAX_CLIENTS];

int client_count = 0;
int server_closed = 0;

FILE *log_fp = NULL;

/** @brief Registra mensagens no arquivo de log do servidor
 *  @details A função é thread-safe, utilizando mutex para garantir
 *           exclusão mútua durante escrita no arquivo.
 *  @param fmt Formato da mensagem (estilo printf)
 */
void write_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    pthread_mutex_lock(&log_mtx);

    if (!log_fp) 
        log_fp = fopen(LOGFILE, "a");
    
    if (log_fp) {
        time_t t = time(NULL);
        struct tm tm = *localtime(&t);
    
        fprintf(log_fp, "[%04d-%02d-%02d %02d:%02d:%02d] ",
            tm.tm_year+1900, tm.tm_mon+1, tm.tm_mday,
            tm.tm_hour, tm.tm_min, tm.tm_sec);
        vfprintf(log_fp, fmt, ap);
        fprintf(log_fp, "\n");
    
        fflush(log_fp);
    }
    
    pthread_mutex_unlock(&log_mtx);
    va_end(ap);
}

/** @brief Verifica se um eleitor já votou
 *  @details A função percorre a lista encadeada de eleitores. Deve ser chamada
 *           com o mutex `voters_mtx` já bloqueado.
 *  @param voter_id ID do eleitor a verificar
 *  @return 1 se o eleitor já votou, 0 caso contrário
 */
int voter_exists_locked(const char *voter_id) {
    VoterNode *cur = voters_head;

    while (cur) {
        if (strcmp(cur->id, voter_id) == 0) return 1;
        cur = cur->next;
    }

    return 0;
}

/** @brief Registra um novo eleitor na lista de votantes
 *  @details A função insere um novo nó na cabeça da lista. Deve ser chamada
 *           com o mutex `voters_mtx` já bloqueado.
 *  @param voter_id ID do eleitor
 *  @return 1 se o eleitor foi adicionado; 0 se ele já existia na lista
 */
int add_voter_locked(const char *voter_id) {
    if (voter_exists_locked(voter_id)) 
        return 0;
    
    VoterNode *n = calloc(1, sizeof(VoterNode));
    n->id = strdup(voter_id);
    n->next = voters_head;
    voters_head = n;
    
    return 1;
}

/** @brief Envia o resultado final da eleição para todos os clientes conectados
 *  @details A mensagem enviada segue o formato:
 *           "CLOSED FINAL <k> <op1>:<votos> ...\n".
 *           Usado após ADMIN CLOSE.
 */
void broadcast_closed_final() {
    char buf[LINE_BUF];
    
    pthread_mutex_lock(&counts_mtx);
    
    int k = opt_count;
    int pos = 0;
    pos += snprintf(buf+pos, sizeof(buf)-pos, "CLOSED FINAL %d", k);
    
    for (int i = 0; i < k; ++i) {
        pos += snprintf(buf+pos, sizeof(buf)-pos, " %s:%d", options[i], counts[i]);
    }
    
    pos += snprintf(buf+pos, sizeof(buf)-pos, "\n");
    pthread_mutex_unlock(&counts_mtx);

    pthread_mutex_lock(&clients_mtx);
    
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (clients[i].alive) {
            send(clients[i].sock, buf, strlen(buf), 0);
        }
    }
    
    pthread_mutex_unlock(&clients_mtx);
}

/** @brief Salva o resultado final da votação em arquivo
 *  @details Os resultados são gravados no arquivo RESULTFILE no formato:
 *           "<opção>:<votos>\n"
 *  @return Nada
 */
void save_result_file() {
    FILE *file = fopen(RESULTFILE, "w");

    if (!file) {
        write_log(">> erro ao abrir %s: %s", RESULTFILE, strerror(errno));
        return;
    }

    pthread_mutex_lock(&counts_mtx);
    
    for (int i = 0; i < opt_count; ++i) {
        fprintf(file, "%s:%d\n", options[i], counts[i]);
    }

    pthread_mutex_unlock(&counts_mtx);
    
    fclose(file);
    
    write_log(">> resultado final salvo em %s", RESULTFILE);
}

/** @brief Registra um novo cliente no vetor global de conexões
 *  @details Procura a primeira posição livre no array `clients` e armazena
 *           o socket e marca como ativo.
 *  @param sock Socket do cliente
 *  @return Índice no vetor `clients`, ou -1 se não houver espaço
 */
int register_client(int sock) {
    pthread_mutex_lock(&clients_mtx);
    int idx = -1;
    
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (!clients[i].alive) {
            clients[i].sock = sock;
            clients[i].alive = 1;
            idx = i;
            client_count++;
            break;
        }
    }

    pthread_mutex_unlock(&clients_mtx);
    
    return idx;
}

/** @brief Remove um cliente do vetor global de conexões
 *  @details Fecha o socket do cliente e marca sua entrada como inativa.
 *  @param idx Índice do cliente no vetor `clients`
 */
void unregister_client(int idx) {
    pthread_mutex_lock(&clients_mtx);

    if (idx >=0 && idx < MAX_CLIENTS && clients[idx].alive) {
        close(clients[idx].sock);
        clients[idx].alive = 0;
        client_count--;
    }
    
    pthread_mutex_unlock(&clients_mtx);
}

/** @brief Envia para um cliente o placar atual ou final
 *  @details Caso o servidor esteja fechado, envia "CLOSED FINAL".
 *           Caso contrário, envia "SCORE".
 *  @param sock Socket do cliente destinatário
 */
void send_score_to_sock(int sock) {
    char buf[LINE_BUF];

    pthread_mutex_lock(&counts_mtx);
    
    int k = opt_count;
    int pos = 0;
    
    if (server_closed) {
        pos += snprintf(buf+pos, sizeof(buf)-pos, "CLOSED FINAL %d", k);
    } else {
        pos += snprintf(buf+pos, sizeof(buf)-pos, "SCORE %d", k);
    }
    
    for (int i = 0; i < k; ++i) {
        pos += snprintf(buf+pos, sizeof(buf)-pos, " %s:%d", options[i], counts[i]);
    }
    
    pos += snprintf(buf+pos, sizeof(buf)-pos, "\n");
    
    pthread_mutex_unlock(&counts_mtx);
    
    send(sock, buf, strlen(buf), 0);
}

/** @brief Remove quebras de linha (\n ou \r\n) do final de uma string
 *  @details A função modifica a string passada por argumento.
 *  @param s String a ser tratada
 */
void trim_newline(char *s) {
    size_t n = strlen(s);
    
    if (n==0) return;
    
    if (s[n-1]=='\n' || s[n-1]=='\r') s[n-1]=0;
    
    if (n>1 && (s[n-2]=='\r' || s[n-2]=='\n')) s[n-2]=0;
}

/** @brief Thread responsável pelo atendimento de um cliente
 *  @details Essa thread processa os comandos do cliente:
 *           - HELLO <id>
 *           - LIST
 *           - VOTE <opção>
 *           - SCORE
 *           - BYE
 *           Cada cliente possui sua própria thread.
 *  @param arg Ponteiro para o socket do cliente
 *  @return NULL
 */
void *client_thread(void *arg) {
    int sock = *(int*)arg;

    free(arg);
    
    int idx = register_client(sock);
    char buf[LINE_BUF];
    char voter_id[128] = {0};
    int welcomed = 0;

    while (1) {
        ssize_t r = recv(sock, buf, sizeof(buf)-1, 0);

        if (r <= 0) {
            write_log("Cliente desconectou (sock=%d)", sock);
            break;
        }

        buf[r]=0;
        
        char *line = strtok(buf, "\n");
        
        while (line) {
            char cmdline[LINE_BUF];
            snprintf(cmdline, sizeof(cmdline), "%s", line);
            trim_newline(cmdline);
        
            if (strncmp(cmdline, "HELLO ", 6) == 0) {
                strncpy(voter_id, cmdline+6, sizeof(voter_id)-1);
                welcomed = 1;
                char resp[LINE_BUF];
                snprintf(resp, sizeof(resp), "WELCOME %s\n", voter_id);
                send(sock, resp, strlen(resp), 0);
                write_log("HELLO from %s (sock=%d)", voter_id, sock);
            
            } else if (strncmp(cmdline, "LIST", 4) == 0) {
                if (!welcomed) {
                    send(sock, "ERR INVALID_HELLO\n", 18, 0);
                
                } else {
                    char out[LINE_BUF];
                    int pos = 0;
                    pos += snprintf(out+pos, sizeof(out)-pos, "OPTIONS %d", opt_count);
                    for (int i = 0; i < opt_count; ++i) pos += snprintf(out+pos, sizeof(out)-pos, " %s", options[i]);
                    pos += snprintf(out+pos, sizeof(out)-pos, "\n");
                    send(sock, out, strlen(out), 0);
                }

            } else if (strncmp(cmdline, "VOTE ", 5) == 0) {
                if (!welcomed) {
                    send(sock, "ERR INVALID_HELLO\n", 18, 0);
                } else {
                    if (server_closed) {
                        send(sock, "ERR CLOSED\n", 11, 0);
                        write_log("VOTE rejected (closed) from %s", voter_id);
                    
                    } else {
                        char *opt = cmdline + 5;
                        pthread_mutex_lock(&voters_mtx);
                        int already = voter_exists_locked(voter_id);
                    
                        if (already) {
                            pthread_mutex_unlock(&voters_mtx);
                            send(sock, "ERR DUPLICATE\n", 14, 0);
                            write_log("ERR DUPLICATE for %s", voter_id);
                    
                        } else {
                            int found = -1;
                            
                            for (int i = 0; i < opt_count; ++i) {
                                if (strcmp(opt, options[i]) == 0) { found = i; break; }
                            }

                            if (found < 0) {
                                pthread_mutex_unlock(&voters_mtx);
                                send(sock, "ERR INVALID_OPTION\n", 20, 0);
                                write_log("ERR INVALID_OPTION from %s: %s", voter_id, opt);
                            
                            } else {
                                add_voter_locked(voter_id);
                                pthread_mutex_unlock(&voters_mtx);

                                pthread_mutex_lock(&counts_mtx);
                                counts[found]++;
                                pthread_mutex_unlock(&counts_mtx);

                                char ok[LINE_BUF];
                                snprintf(ok, sizeof(ok), "OK VOTED %s\n", opt);
                                send(sock, ok, strlen(ok), 0);
                                write_log("VOTED %s -> %s", voter_id, opt);
                            }
                        }
                    }
                }

            } else if (strncmp(cmdline, "SCORE", 5) == 0) {
                send_score_to_sock(sock);
                write_log("SCORE requested by %s", (welcomed? voter_id: "unknown"));

            } else if (strncmp(cmdline, "BYE", 3) == 0) {
                send(sock, "BYE\n", 4, 0);
                write_log("BYE from %s", (welcomed? voter_id: "unknown"));
                goto finish;

            } else {
                send(sock, "ERR UNKNOWN\n", 12, 0);
            }

            line = strtok(NULL, "\n");
        }
    }

finish:
    if (idx >= 0) unregister_client(idx);
    return NULL;
}

/** @brief Thread que processa comandos administrativos via stdin
 *  @details Comandos suportados:
 *           - ADMIN CLOSE → encerra votação e salva resultados
 *           - ADMIN SAVE → salva resultado parcial
 *  @param arg Não utilizado
 *  @return NULL
 */
void *admin_thread(void *arg) {
    (void)arg;
    char line[LINE_BUF];
    
    while (fgets(line, sizeof(line), stdin)) {
        trim_newline(line);

        if (strcmp(line, "ADMIN CLOSE") == 0) {
            write_log("ADMIN CLOSE received");
            pthread_mutex_lock(&counts_mtx);
            server_closed = 1;
            pthread_mutex_unlock(&counts_mtx);

            broadcast_closed_final();

            save_result_file();

            write_log("Eleição encerrada pelo admin.");

        } else if (strlen(line) == 0) {
            continue;

        } else if (strcmp(line, "ADMIN SAVE") == 0) {
            save_result_file();

        } else {
            fprintf(stderr, "Comando admin inválido. Use: ADMIN CLOSE\n");
        }
    }
    return NULL;
}

/** @brief Tratador para SIGINT (Ctrl+C)
 *  @details Garante que o resultado seja salvo antes de finalizar a execução.
 *  @param sig Código do sinal recebido
 */
void handle_sigint(int sig) {
    (void)sig;

    write_log("SIGINT recebido, encerrando servidor...");
    
    save_result_file();
    
    if (log_fp) fclose(log_fp);
    
    exit(0);
}

/** @brief Função principal do servidor de votação
 *  @details Inicializa estruturas, abre socket, cria thread admin,
 *           aceita conexões e cria threads de cliente.
 *  @param argc Número de argumentos
 *  @param argv Argumentos:
 *              - argv[1]: porta
 *              - argv[2..n]: opções de voto
 *  @return 0 em caso de sucesso, 1 em caso de erro
 */
int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, ">> uso: %s <porta> <op1> <op2> <op3> ...\n", argv[0]);
        return 1;
    }

    signal(SIGINT, handle_sigint);

    int port = atoi(argv[1]);
    opt_count = argc - 2;
    options = &argv[2];

    counts = calloc(opt_count, sizeof(int));
    
    for (int i = 0; i < MAX_CLIENTS; ++i) clients[i].alive = 0;

    log_fp = fopen(LOGFILE, "a");
    if (!log_fp) {
        perror("fopen log");
    }

    write_log("Servidor iniciado na porta %d", port);
    write_log("Opções:");

    for (int i = 0; i < opt_count; ++i) write_log("  %s", options[i]);

    pthread_t admin_tid;
    pthread_create(&admin_tid, NULL, admin_thread, NULL);

    int listenfd = socket(AF_INET, SOCK_STREAM, 0);
    if (listenfd < 0) { perror("socket"); return 1; }
    int opt = 1;
    setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in servaddr;
    memset(&servaddr, 0, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_addr.s_addr = INADDR_ANY;
    servaddr.sin_port = htons(port);

    if (bind(listenfd, (struct sockaddr*)&servaddr, sizeof(servaddr)) < 0) {
        perror("bind"); return 1;
    }
    if (listen(listenfd, 128) < 0) { perror("listen"); return 1; }

    write_log("Aguardando conexões...");

    while (1) {
        struct sockaddr_in cliaddr;
        socklen_t clilen = sizeof(cliaddr);
        int connfd = accept(listenfd, (struct sockaddr*)&cliaddr, &clilen);
        if (connfd < 0) {
            if (errno == EINTR) continue;
            perror("accept");
            continue;
        }
        int *pclient = malloc(sizeof(int));
        *pclient = connfd;
        pthread_t tid;
        if (pthread_create(&tid, NULL, client_thread, pclient) != 0) {
            perror("pthread_create");
            close(connfd);
            free(pclient);
        } else {
            pthread_detach(tid);
            write_log("Nova conexão de %s:%d (sock=%d)",
                inet_ntoa(cliaddr.sin_addr), ntohs(cliaddr.sin_port), connfd);
        }
    }

    return 0;
}
