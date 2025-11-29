# Sistema de Votação Distribuído em Tempo Real

Este projeto implementa um sistema de votação baseado no modelo **Cliente-Servidor** utilizando **Sockets TCP**.  
O servidor é responsável por gerenciar conexões, votos e resultados; o cliente atua como a interface entre o usuário e o sistema.

**Autor:** Vitor Alves Pereira, 10410862

---

## Funcionalidades

### Servidor
- Gerenciamento de conexões via TCP.
- Recebimento e contabilização de votos.
- Garantia de voto único por cliente.
- Disponibilização de placar parcial e final.
- Encerramento da votação via comando administrativo.
- Registro de logs no diretório `/log`.

### Cliente
- Estabelecimento de conexão com o servidor.
- Envio de comandos para votação, consulta ou encerramento.
- Validação das entradas antes do envio.
- Exibição das respostas enviadas pelo servidor.
- Encerramento seguro da conexão.

---

## Estrutura de Diretórios
- docs: Documentação e relatatórios do projeto. 
- log: Arquivos de log gerados pelo servidor. 
- out: Arquivos de saída (ex.: placar_final.txt). 
- src: Código-fonte (servidor, cliente e utilitários): server.c e client.c

---

## Compilação

### Compilar o servidor
```bash
gcc src/server.c -o server
```

### Compilar o cliente
```
gcc src/client.c -o client
```



