/* phvm_host.c — host (Windows/Linux) entry point
 * Compiles phvm.c + phc.c into a single executable.
 * Usage:
 *   phvm run   <file.pbc>   — run bytecode
 *   phvm build <file.ph>    — compile source to .pbc
 *   phvm       <file.ph>    — compile + run (one step)
 */
#include "ph_platform.h"

/* Declared in phvm.c and phc.c */
int phvm_main(int argc, char **argv);
int phc_main(int argc, char **argv);
int phc_compile(const char *src, const char *out_path);

int main(int argc, char **argv) {
    if (argc < 2) {
        printf("phvm — portable vm runtime\n");
        printf("  phvm run   <file.pbc>   run bytecode\n");
        printf("  phvm build <file.ph>    compile to bytecode\n");
        printf("  phvm       <file.ph>    compile and run\n");
        return 1;
    }

    /* phvm run file.pbc */
    if (!strcmp(argv[1], "run") && argc >= 3) {
        char *args[2] = { argv[0], argv[2] };
        return phvm_main(2, args);
    }

    /* phvm build file.ph [out.pbc] */
    if (!strcmp(argv[1], "build") && argc >= 3) {
        char *args[4];
        args[0] = argv[0]; args[1] = argv[2];
        if (argc >= 4) { args[2] = argv[3]; return phc_main(3, args); }
        else return phc_main(2, args);
    }

    /* phvm file.ph — compile to temp, then run */
    if (argc == 2) {
        const char *src_path = argv[1];
        /* check .pbc vs .ph */
        int n = 0; while(src_path[n]) n++;
        if (n >= 4 && src_path[n-4]=='.' && src_path[n-3]=='p' &&
                      src_path[n-2]=='b' && src_path[n-1]=='c') {
            /* already bytecode */
            char *args[2] = { argv[0], (char *)src_path };
            return phvm_main(2, args);
        }

        /* compile first */
        char out_path[256];
        int i=0; while(src_path[i]&&i<255){out_path[i]=src_path[i];i++;} out_path[i]='\0';
        /* replace .ph with .pbc */
        int dot=i;
        for(int j=0;j<i;j++) if(src_path[j]=='.') dot=j;
        out_path[dot]='.'; out_path[dot+1]='p'; out_path[dot+2]='b'; out_path[dot+3]='c'; out_path[dot+4]='\0';

        /* read source */
        FILE *f = fopen(src_path, "r");
        if (!f) { printf("phvm: cannot open '%s'\n", src_path); return 1; }
        fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
        char *src = (char *)malloc((size_t)(sz + 1));
        fread(src, 1, (size_t)sz, f); src[sz] = '\0';
        fclose(f);

        int ok = phc_compile(src, out_path);
        free(src);
        if (!ok) return 1;

        char *args[2] = { argv[0], out_path };
        return phvm_main(2, args);
    }

    printf("phvm: unknown command '%s'\n", argv[1]);
    return 1;
}
