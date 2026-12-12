<!-- image_snippets.md: los dos snippets que se agregaron a ~/qnx-work/vm/local/snippets para que
     sshd funcione en QNX 8.0 bajo QEMU sin KVM, y cómo reconstruir la imagen. Es nota de trabajo
     local, no el README: el README del repo describirá solo lo que ya corre de punta a punta.
     El detalle con fecha y la causa viven en la base de conocimiento privada. -->

# Snippets de la imagen QNX (QEMU, sin KVM)

Append to `~/qnx-work/vm/local/snippets/post_start.custom`:

```sh
# QEMU without KVM (TCG): QNX 8.0's OpenSSL hits "Memory fault" on its optimized CPU paths.
# OPENSSL_ia32cap=0 forces the generic C code. sshd is restarted here because the one in startup.sh dies.
OPENSSL_ia32cap=0 /system/bin/sshd -f /system/etc/ssh/sshd_config
```

Append to `~/qnx-work/vm/local/snippets/profile.custom`:

```sh
export OPENSSL_ia32cap=0
```

Rebuild:

```sh
cd ~/qnx-work/vm && source ~/qnx800/qnxsdp-env.sh && \
mkqnximage --type=qemu --arch=x86_64 --graphics=no --ssh-ident=$HOME/.ssh/id_ed25519.pub --build
```
