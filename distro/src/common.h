#ifndef PLANUX_COMMON_H
#define PLANUX_COMMON_H

#include <stddef.h>

int write_all(int fd, const void *data, size_t size);
char *join_path(const char *left, const char *right);
int report_errno(const char *path);

int cmd_ls(int argc, char **argv);
int cmd_cp(int argc, char **argv);
int cmd_rm(int argc, char **argv);
int cmd_cat(int argc, char **argv);
int cmd_mkdir(int argc, char **argv);
int cmd_pwd(int argc, char **argv);
int cmd_echo(int argc, char **argv);
int cmd_printf(int argc, char **argv);
int cmd_touch(int argc, char **argv);
int cmd_uname(int argc, char **argv);
int cmd_sleep(int argc, char **argv);
int cmd_suspend(int argc, char **argv);
int cmd_hibernate(int argc, char **argv);
int cmd_doctor(int argc, char **argv);
int cmd_power(int argc, char **argv);

#endif
