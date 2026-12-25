IMAGE_BASE 00100000
TARGET ELF 29e20
  REF From: 0011fa58 To: 00129e20 Type: READ Op: 1 ANALYSIS CONTAINING 0011f208 _INIT_0
  REF From: 0011f524 To: 00129e20 Type: READ Op: 1 ANALYSIS CONTAINING 0011f208 _INIT_0
TARGET ELF 29e28
  REF From: 0011fa64 To: 00129e28 Type: READ Op: 1 ANALYSIS CONTAINING 0011f208 _INIT_0
  REF From: 0011f530 To: 00129e28 Type: READ Op: 1 ANALYSIS CONTAINING 0011f208 _INIT_0
TARGET ELF 29eb0
  REF From: 0011f7e8 To: 00129eb0 Type: READ Op: 1 ANALYSIS CONTAINING 0011f208 _INIT_0
  REF From: 0011f984 To: 00129eb0 Type: READ Op: 1 ANALYSIS CONTAINING 0011f208 _INIT_0
TARGET ELF 1634c
  REF From: 0010f030 To: 0011634c Type: UNCONDITIONAL_CALL Op: 0 DEFAULT CONTAINING 00107598 FUN_00107598
  REF From: 0010f080 To: 0011634c Type: UNCONDITIONAL_CALL Op: 0 DEFAULT CONTAINING 00107598 FUN_00107598
TARGET ELF 16520
  REF From: 0010f750 To: 00116520 Type: UNCONDITIONAL_CALL Op: 0 DEFAULT CONTAINING 00107598 FUN_00107598
  REF From: 0010f768 To: 00116520 Type: UNCONDITIONAL_CALL Op: 0 DEFAULT CONTAINING 00107598 FUN_00107598
TARGET ELF 175b8
  REF From: 00116c9c To: 001175b8 Type: UNCONDITIONAL_CALL Op: 0 DEFAULT CONTAINING 00116520 FUN_00116520
  REF From: 00116fc0 To: 001175b8 Type: UNCONDITIONAL_CALL Op: 0 DEFAULT CONTAINING 00116df4 FUN_00116df4
TARGET ELF 17758
  REF From: 00116cd8 To: 00117758 Type: UNCONDITIONAL_CALL Op: 0 DEFAULT CONTAINING 00116520 FUN_00116520
  REF From: 00116ff8 To: 00117758 Type: UNCONDITIONAL_CALL Op: 0 DEFAULT CONTAINING 00116df4 FUN_00116df4

===== FUNCTION 001134e0 FUN_001134e0 =====

undefined8 FUN_001134e0(char *param_1)

{
  char cVar1;
  char cVar2;
  long lVar3;
  size_t sVar4;
  undefined8 uVar5;
  
  uVar5 = 0;
  if (param_1 != (char *)0x0) {
    if (((*param_1 == '/') && (sVar4 = strnlen(param_1,0x1000), 0xfffffffffffff001 < sVar4 - 0x1000)
        ) && (param_1[sVar4 - 1] != '/')) {
      for (param_1 = param_1 + 1; cVar1 = *param_1, cVar1 != '\0'; param_1 = param_1 + lVar3) {
        lVar3 = 0;
        cVar2 = cVar1;
        while ((cVar2 != '\0' && (cVar2 != '/'))) {
          cVar2 = param_1[lVar3 + 1];
          lVar3 = lVar3 + 1;
        }
        if (lVar3 == 0) goto LAB_0011353c;
        if (lVar3 == 2) {
          if ((cVar1 == '.') && (param_1[1] == '.')) goto LAB_0011353c;
        }
        else if (lVar3 == 1 && cVar1 == '.') goto LAB_0011353c;
        if (cVar2 == '/') {
          param_1 = param_1 + 1;
        }
      }
      uVar5 = 1;
    }
    else {
LAB_0011353c:
      uVar5 = 0;
    }
  }
  return uVar5;
}



===== FUNCTION 001135c8 FUN_001135c8 =====

void FUN_001135c8(int *param_1,char *param_2)

{
  long lVar1;
  undefined1 in_ZR;
  int __fd;
  int iVar2;
  undefined8 uVar3;
  stat sStack_c0;
  
  lVar1 = tpidr_el0;
  sStack_c0.__unused[2] = *(long *)(lVar1 + 0x28);
  uVar3 = 1;
  if (((param_1 != (int *)0x0) && (param_2 != (char *)0x0)) &&
     (in_ZR = *param_2 == '/', (bool)in_ZR)) {
    memset(param_1,0,0x1004);
    *param_1 = -1;
    __fd = __open_2(param_2,0x84000);
    if (__fd < 0) {
      uVar3 = 2;
    }
    else {
      iVar2 = fstat(__fd,&sStack_c0);
      if (iVar2 == 0) {
        in_ZR = ((uint)sStack_c0.st_nlink & 0xf000) == 0x4000;
        if ((bool)in_ZR) {
          uVar3 = FUN_001136ec(__fd,param_1 + 1);
          if ((int)uVar3 == 0) {
            *param_1 = __fd;
          }
          else {
            close(__fd);
            uVar3 = 3;
          }
          goto LAB_001136b8;
        }
      }
      close(__fd);
      uVar3 = 4;
    }
  }
LAB_001136b8:
  FUN_00114c70(*(undefined8 *)(lVar1 + 0x28),uVar3);
  if ((bool)in_ZR) {
    return;
  }
                    /* WARNING: Subroutine does not return */
  __stack_chk_fail();
}



===== FUNCTION 001136ec FUN_001136ec =====

void FUN_001136ec(undefined8 param_1,char *param_2)

{
  long lVar1;
  bool bVar2;
  uint uVar3;
  int iVar4;
  ulong uVar5;
  char *pcVar6;
  char acStack_80 [72];
  undefined8 local_38;
  
  lVar1 = tpidr_el0;
  local_38 = *(undefined8 *)(lVar1 + 0x28);
  if (DAT_0012fa18 == 0) {
    DAT_0012edf4 = DAT_0012ede8 ^ 0x59;
    DAT_0012edf5 = DAT_0012ede9 ^ 0xf4;
    DAT_0012edf6 = DAT_0012edea ^ 0x11;
    DAT_0012edf7 = DAT_0012edeb ^ 0x7d;
    DAT_0012edf8 = DAT_0012edec ^ 0x52;
    DAT_0012edf9 = DAT_0012eded ^ 0xa2;
    DAT_0012edfa = DAT_0012edee ^ 0xef;
    DAT_0012edfb = DAT_0012edef ^ 0x8b;
    DAT_0012edfc = DAT_0012edf0 ^ 0x2e;
    DAT_0012edfd = DAT_0012edf1 ^ 0x2c;
    DAT_0012edfe = DAT_0012edf2 ^ 0x34;
  }
  DAT_0012fa18 = 1;
  uVar3 = FUN_00114a8c(acStack_80);
  bVar2 = uVar3 == 0x3f;
  if (uVar3 < 0x40) {
    uVar5 = readlink(acStack_80,param_2,0xfff);
    bVar2 = uVar5 == 0xffe;
    if (uVar5 < 0xfff) {
      param_2[uVar5] = '\0';
      pcVar6 = strstr(param_2,(char *)&DAT_0012edf4);
      bVar2 = pcVar6 == (char *)0x0;
      iVar4 = -(uint)!bVar2;
      goto LAB_00113874;
    }
  }
  iVar4 = -1;
LAB_00113874:
  FUN_00114c70(*(undefined8 *)(lVar1 + 0x28),iVar4);
  if (bVar2) {
    return;
  }
                    /* WARNING: Subroutine does not return */
  __stack_chk_fail();
}



===== FUNCTION 001138cc FUN_001138cc =====

void FUN_001138cc(int *param_1,long param_2,int *param_3)

{
  long lVar1;
  undefined1 in_ZR;
  int iVar2;
  int iVar3;
  undefined8 uVar4;
  size_t __n;
  long *__s2;
  stat asStack_10e0 [29];
  undefined8 local_58;
  
  lVar1 = tpidr_el0;
  __s2 = asStack_10e0[0].__unused + 1;
  local_58 = *(undefined8 *)(lVar1 + 0x28);
  if (param_1 != (int *)0x0) {
    uVar4 = 1;
    if ((param_3 == (int *)0x0) || (iVar3 = *param_1, iVar3 < 0)) goto LAB_00113934;
    iVar2 = FUN_001134e0(param_2);
    if (iVar2 != 0) {
      iVar3 = __openat_2(iVar3,param_2 + 1,0x80100);
      if (iVar3 < 0) {
        uVar4 = 2;
        goto LAB_00113934;
      }
      iVar2 = fstat(iVar3,asStack_10e0);
      if ((iVar2 != 0) ||
         (in_ZR = ((uint)asStack_10e0[0].st_nlink & 0xf000) == 0x8000, !(bool)in_ZR)) {
        close(iVar3);
        uVar4 = 4;
        goto LAB_00113934;
      }
      iVar2 = FUN_001136ec(iVar3,__s2);
      if (iVar2 == 0) {
        __n = strlen((char *)(param_1 + 1));
        in_ZR = __n == 1;
        if (((bool)in_ZR) && (in_ZR = (char)param_1[1] == '/', (bool)in_ZR)) {
          in_ZR = asStack_10e0[0].__unused[1]._1_1_ != '\0' &&
                  (char)asStack_10e0[0].__unused[1] == '/';
          if ((bool)in_ZR) {
LAB_00113a50:
            uVar4 = 0;
            *param_3 = iVar3;
            goto LAB_00113934;
          }
        }
        else {
          iVar2 = strncmp((char *)(param_1 + 1),(char *)__s2,__n);
          if ((iVar2 == 0) && (in_ZR = *(char *)((long)__s2 + __n) == '/', (bool)in_ZR))
          goto LAB_00113a50;
        }
      }
      close(iVar3);
      uVar4 = 3;
      goto LAB_00113934;
    }
  }
  uVar4 = 1;
LAB_00113934:
  FUN_00114c70(*(undefined8 *)(lVar1 + 0x28),uVar4);
  if ((bool)in_ZR) {
    return;
  }
                    /* WARNING: Subroutine does not return */
  __stack_chk_fail();
}



===== FUNCTION 00114278 FUN_00114278 =====

ulong FUN_00114278(long param_1,undefined8 param_2,undefined8 param_3,undefined8 param_4,
                  undefined4 param_5)

{
  long lVar1;
  undefined1 in_ZR;
  uint uVar2;
  ulong uVar3;
  ulong uVar4;
  int local_60 [6];
  undefined8 local_48;
  
  lVar1 = tpidr_el0;
  local_48 = *(undefined8 *)(lVar1 + 0x28);
  uVar3 = FUN_001138cc(param_2,param_3,local_60);
  uVar4 = uVar3 & 0xffffffff;
  if ((int)uVar3 == 0) {
    uVar3 = FUN_00113a70(param_1,local_60[0],param_4,param_5);
    uVar4 = uVar3 & 0xffffffff;
    if ((int)uVar3 == 0) {
      *(undefined4 *)(param_1 + 4) = 1;
    }
    else {
      uVar2 = close(local_60[0]);
      uVar3 = (ulong)uVar2;
    }
  }
  FUN_00114c70(*(undefined8 *)(lVar1 + 0x28),uVar3);
  if ((bool)in_ZR) {
    return uVar4;
  }
                    /* WARNING: Subroutine does not return */
  __stack_chk_fail();
}



===== FUNCTION 0011634c FUN_0011634c =====

bool FUN_0011634c(void)

{
  bool bVar1;
  char *pcVar2;
  
  if (DAT_0012fa30 == 0) {
    DAT_0012ef50 = DAT_0012ef30 ^ 0x59;
    DAT_0012ef51 = DAT_0012ef31 ^ 0xf4;
    DAT_0012ef52 = DAT_0012ef32 ^ 0x11;
    DAT_0012ef53 = DAT_0012ef33 ^ 0x7d;
    DAT_0012ef54 = DAT_0012ef34 ^ 0x52;
    DAT_0012ef55 = DAT_0012ef35 ^ 0xa2;
    DAT_0012ef56 = DAT_0012ef36 ^ 0xef;
    DAT_0012ef57 = DAT_0012ef37 ^ 0x8b;
    DAT_0012ef58 = DAT_0012ef38 ^ 0x2e;
    DAT_0012ef59 = DAT_0012ef39 ^ 0x2c;
    DAT_0012ef5a = DAT_0012ef3a ^ 0x34;
    DAT_0012ef5b = DAT_0012ef3b ^ 0x66;
    DAT_0012ef5c = DAT_0012ef3c ^ 0x8d;
    DAT_0012ef5d = DAT_0012ef3d ^ 0x29;
    DAT_0012ef5e = DAT_0012ef3e ^ 0x2c;
    DAT_0012ef5f = DAT_0012ef3f ^ 0x47;
    DAT_0012ef60 = DAT_0012ef40 ^ 0x4c;
    DAT_0012ef61 = DAT_0012ef41 ^ 0x45;
    DAT_0012ef62 = DAT_0012ef42 ^ 0x83;
    DAT_0012ef63 = DAT_0012ef43 ^ 0xa4;
    DAT_0012ef64 = DAT_0012ef44 ^ 0x73;
    DAT_0012ef65 = DAT_0012ef45 ^ 0x5b;
    DAT_0012ef66 = DAT_0012ef46 ^ 5;
    DAT_0012ef67 = DAT_0012ef47 ^ 0x2e;
    DAT_0012ef68 = DAT_0012ef48 ^ 0xa2;
    DAT_0012ef69 = DAT_0012ef49 ^ 0x38;
  }
  DAT_0012fa30 = 1;
  pcVar2 = getenv((char *)&DAT_0012ef50);
  bVar1 = false;
  if (pcVar2 != (char *)0x0) {
    bVar1 = *pcVar2 != '\0';
  }
  return bVar1;
}



===== FUNCTION 00116520 FUN_00116520 =====

void FUN_00116520(void)

{
  undefined1 in_ZR;
  bool bVar1;
  int iVar2;
  int *piVar3;
  char *pcVar4;
  undefined8 uVar5;
  int *piVar6;
  undefined4 *puVar7;
  ulong uVar8;
  undefined4 uVar9;
  long unaff_x24;
  long unaff_x29;
  int local_f0 [4];
  undefined8 local_e0;
  uint local_d0 [4];
  uint local_c0 [4];
  int local_b0;
  short local_ac;
  short local_aa;
  int local_a8;
  uint local_a4;
  uint local_a0;
  long local_9c;
  int local_94;
  undefined8 local_90;
  long lStack_88;
  ulong local_80;
  undefined8 uStack_78;
  char *local_70 [2];
  
  piVar3 = (int *)FUN_00117bb8();
  *(undefined8 *)(unaff_x29 + -8) = *(undefined8 *)(unaff_x24 + 0x28);
  if (DAT_0012fa34 == 0) {
    DAT_0012effc = DAT_0012efec ^ 0x61;
    DAT_0012effd = DAT_0012efed ^ 6;
    DAT_0012effe = DAT_0012efee ^ 0xd3;
    DAT_0012efff = DAT_0012efef ^ 0x1e;
    DAT_0012f000 = DAT_0012eff0 ^ 0xe4;
    DAT_0012f001 = DAT_0012eff1 ^ 99;
    DAT_0012f002 = DAT_0012eff2 ^ 0x45;
    DAT_0012f003 = DAT_0012eff3 ^ 0xf5;
    DAT_0012f004 = DAT_0012eff4 ^ 0xa5;
    DAT_0012f005 = DAT_0012eff5 ^ 0x2b;
    DAT_0012f006 = DAT_0012eff6 ^ 0xac;
    DAT_0012f007 = DAT_0012eff7 ^ 0x1e;
    DAT_0012f008 = DAT_0012eff8 ^ 0xcc;
    DAT_0012f009 = DAT_0012eff9 ^ 0x7c;
    DAT_0012f00a = DAT_0012effa ^ 0xaa;
    DAT_0012f00b = DAT_0012effb ^ 0xcb;
    DAT_0012efd0 = DAT_0012efb0 ^ 0x49;
    DAT_0012efd1 = DAT_0012efb1 ^ 0xa0;
    DAT_0012efd2 = DAT_0012efb2 ^ 0x6e;
    DAT_0012efd3 = DAT_0012efb3 ^ 0x55;
    DAT_0012efd4 = DAT_0012efb4 ^ 0x68;
    DAT_0012efd5 = DAT_0012efb5 ^ 0xe;
    DAT_0012efd6 = DAT_0012efb6 ^ 0x5e;
    DAT_0012efd7 = DAT_0012efb7 ^ 0x69;
    DAT_0012efd8 = DAT_0012efb8 ^ 0xfe;
    DAT_0012efd9 = DAT_0012efb9 ^ 0x6a;
    DAT_0012efda = DAT_0012efba ^ 0x39;
    DAT_0012efdb = DAT_0012efbb ^ 100;
    DAT_0012efdc = DAT_0012efbc ^ 0x56;
    DAT_0012efdd = DAT_0012efbd ^ 0x44;
    DAT_0012efde = DAT_0012efbe ^ 0xe5;
    DAT_0012efdf = DAT_0012efbf ^ 0x8a;
    DAT_0012efe0 = DAT_0012efc0 ^ 0xa5;
    DAT_0012efe1 = DAT_0012efc1 ^ 0xa4;
    DAT_0012efe2 = DAT_0012efc2 ^ 0x36;
    DAT_0012efe3 = DAT_0012efc3 ^ 2;
    DAT_0012efe4 = DAT_0012efc4 ^ 0x51;
    DAT_0012efe5 = DAT_0012efc5 ^ 0x79;
    DAT_0012efe6 = DAT_0012efc6 ^ 0x3a;
    DAT_0012efe7 = DAT_0012efc7 ^ 0x5a;
    DAT_0012efe8 = DAT_0012efc8 ^ 0x9d;
    DAT_0012f01c = DAT_0012f00c ^ 0xe3;
    DAT_0012f01d = DAT_0012f00d ^ 0xc3;
    DAT_0012f01e = DAT_0012f00e ^ 9;
    DAT_0012f01f = DAT_0012f00f ^ 0x40;
    DAT_0012f020 = DAT_0012f010 ^ 0xaf;
    DAT_0012f021 = DAT_0012f011 ^ 0xee;
    DAT_0012f022 = DAT_0012f012 ^ 0xa9;
    DAT_0012f023 = DAT_0012f013 ^ 0x5a;
    DAT_0012f024 = DAT_0012f014 ^ 100;
    DAT_0012f025 = DAT_0012f015 ^ 0x8d;
    DAT_0012f026 = DAT_0012f016 ^ 0xd5;
    DAT_0012f027 = DAT_0012f017 ^ 0x6e;
    DAT_0012f02a = DAT_0012f01a ^ 0xd3;
    DAT_0012f028 = DAT_0012f018 ^ 1;
    DAT_0012f029 = DAT_0012f019 ^ 0x25;
    DAT_0012f02b = DAT_0012f01b ^ 0x16;
    DAT_0012ef90 = DAT_0012ef70 ^ 0x26;
    DAT_0012ef91 = DAT_0012ef71 ^ 0x1c;
    DAT_0012ef92 = DAT_0012ef72 ^ 0xae;
    DAT_0012ef93 = DAT_0012ef73 ^ 0xe6;
    DAT_0012ef94 = DAT_0012ef74 ^ 0x37;
    DAT_0012ef95 = DAT_0012ef75 ^ 4;
    DAT_0012ef96 = DAT_0012ef76 ^ 0xae;
    DAT_0012ef98 = DAT_0012ef78 ^ 0xac;
    DAT_0012ef97 = DAT_0012ef77 ^ 0x53;
    DAT_0012ef9a = DAT_0012ef7a ^ 0x7a;
    DAT_0012ef99 = DAT_0012ef79 ^ 6;
    DAT_0012ef9b = DAT_0012ef7b ^ 0x67;
    DAT_0012ef9c = DAT_0012ef7c ^ 0xc9;
    DAT_0012ef9d = DAT_0012ef7d ^ 0xa6;
    DAT_0012ef9e = DAT_0012ef7e ^ 0x1a;
    DAT_0012ef9f = DAT_0012ef7f ^ 0x23;
    DAT_0012efa0 = DAT_0012ef80 ^ 0xdc;
    DAT_0012efa1 = DAT_0012ef81 ^ 0x6b;
    DAT_0012efa2 = DAT_0012ef82 ^ 0x2a;
    DAT_0012efa3 = DAT_0012ef83 ^ 0xda;
    DAT_0012efa4 = DAT_0012ef84 ^ 0x44;
    DAT_0012efa5 = DAT_0012ef85 ^ 0xa0;
    DAT_0012efa6 = DAT_0012ef86 ^ 0x3e;
    DAT_0012efa7 = DAT_0012ef87 ^ 0xf;
    DAT_0012efa8 = DAT_0012ef88 ^ 0xf;
    DAT_0012efa9 = DAT_0012ef89 ^ 100;
  }
  DAT_0012fa34 = 1;
  if (piVar3 == (int *)0x0) {
    puVar7 = (undefined4 *)__errno();
    *puVar7 = 0x16;
  }
  else {
    piVar3[0] = 0;
    piVar3[1] = 0;
    *piVar3 = -1;
    pcVar4 = getenv((char *)&DAT_0012efd0);
    local_f0[0] = -1;
    local_e0 = 0xffffffffffffffff;
    if (((pcVar4 == (char *)0x0) || (in_ZR = *pcVar4 == '2', !(bool)in_ZR)) || (pcVar4[1] != '\0'))
    {
      __errno();
      uVar9 = 0x1a18de95;
LAB_00116b1c:
      FUN_00117c00(uVar9);
    }
    else {
      iVar2 = FUN_00117240(&DAT_0012effc,local_c0);
      if ((iVar2 != 0) || (iVar2 = FUN_00117240(&DAT_0012f01c,local_d0), iVar2 != 0))
      goto LAB_00116b20;
      in_ZR = local_d0[0] == 0xffffffff || local_c0[0] == 0xffffffff;
      if (local_d0[0] == 0xffffffff || local_c0[0] == 0xffffffff) {
        __errno();
        uVar9 = 0x6f66008c;
        goto LAB_00116b1c;
      }
      pcVar4 = getenv((char *)&DAT_0012ef90);
      if ((pcVar4 == (char *)0x0) || (*pcVar4 == '\0')) {
        piVar6 = (int *)__errno();
      }
      else {
        puVar7 = (undefined4 *)__errno();
        *(undefined4 **)(unaff_x29 + -0x10) = puVar7;
        *puVar7 = 0;
        uVar8 = strtol(pcVar4,local_70,10);
        piVar6 = *(int **)(unaff_x29 + -0x10);
        if (((*piVar6 == 0) && (in_ZR = 1, local_70[0] != pcVar4)) &&
           (bVar1 = (uVar8 & 0xffffffff80000000) == 0, in_ZR = bVar1 && *local_70[0] == '\0',
           bVar1 && *local_70[0] == '\0')) {
          iVar2 = FUN_00117bec(0x91f0026a);
          if (-1 < iVar2) {
            iVar2 = FUN_00117360(uVar8 & 0xffffffff,0);
            if ((iVar2 == 0) && (iVar2 = socketpair(1,0x80005,0,(int *)&local_e0), iVar2 == 0)) {
              uStack_78 = 0;
              local_90 = 0x1000232463142;
              lStack_88 = (ulong)local_c0[0] << 0x20;
              local_80 = (ulong)local_d0[0];
              iVar2 = FUN_001175b8(uVar8 & 0xffffffff,&local_90,0x20,local_e0._4_4_);
              if (iVar2 == 0) {
                close(local_e0._4_4_);
                uVar8 = local_e0 & 0xffffffff;
                local_e0 = CONCAT44(0xffffffff,(int)local_e0);
                iVar2 = FUN_00117758(uVar8,&local_b0,0x20,local_f0);
                if (iVar2 == 0) {
                  close((int)local_e0);
                  in_ZR = (((local_a8 == 3 && local_aa == 1) && -1 < local_f0[0]) && local_ac == 2)
                          && local_b0 == 0x32463142;
                  if ((((((local_a8 != 3 || local_aa != 1) || -1 >= local_f0[0]) || local_ac != 2)
                        || local_b0 != 0x32463142) || (in_ZR = false, local_a4 != local_c0[0])) ||
                     (in_ZR = (local_a0 != local_d0[0] || local_94 == 0) || local_9c == 0,
                     (local_a0 != local_d0[0] || local_94 == 0) || local_9c == 0)) {
                    FUN_001179c0();
                    **(undefined4 **)(unaff_x29 + -0x10) = 0x47;
                  }
                  else {
                    iVar2 = FUN_00117360(local_f0[0],1);
                    if (iVar2 == 0) {
                      *piVar3 = local_f0[0];
                      if (-1 < local_f0[0]) {
                        uVar5 = 0;
                        goto LAB_00116b4c;
                      }
                      goto LAB_00116b48;
                    }
                    puVar7 = *(undefined4 **)(unaff_x29 + -0x10);
                    uVar9 = *puVar7;
                    close(local_f0[0]);
                    *puVar7 = uVar9;
                  }
                  goto LAB_00116b20;
                }
                puVar7 = *(undefined4 **)(unaff_x29 + -0x10);
                uVar9 = *puVar7;
                iVar2 = (int)local_e0;
              }
              else {
                puVar7 = *(undefined4 **)(unaff_x29 + -0x10);
                uVar9 = *puVar7;
                close((int)local_e0);
                iVar2 = local_e0._4_4_;
              }
              close(iVar2);
              *puVar7 = uVar9;
            }
            goto LAB_00116b20;
          }
          piVar6 = *(int **)(unaff_x29 + -0x10);
        }
      }
      *piVar6 = 0x47;
    }
LAB_00116b20:
    *piVar3 = -1;
  }
LAB_00116b48:
  uVar5 = 0xffffffff;
LAB_00116b4c:
  FUN_00117bf4(*(undefined8 *)(unaff_x24 + 0x28),uVar5);
  if ((bool)in_ZR) {
    FUN_00117c1c();
    return;
  }
                    /* WARNING: Subroutine does not return */
  __stack_chk_fail();
}



===== FUNCTION 00116df4 FUN_00116df4 =====

void FUN_00116df4(undefined8 param_1,undefined8 param_2,uint *param_3)

{
  bool bVar1;
  undefined4 uVar2;
  bool bVar3;
  short sVar4;
  undefined1 in_ZR;
  bool bVar5;
  bool bVar6;
  bool bVar7;
  bool bVar8;
  bool bVar9;
  int iVar10;
  uint uVar11;
  uint uVar12;
  uint uVar13;
  uint uVar14;
  int *piVar15;
  size_t sVar16;
  uint *puVar17;
  undefined4 *puVar18;
  char *__string;
  undefined8 uVar19;
  long unaff_x27;
  long unaff_x29;
  undefined1 auVar20 [16];
  int local_1600;
  short local_15fc;
  short local_15fa;
  int local_15f8;
  uint local_15f4;
  uint local_15f0;
  int local_15ec;
  int local_15e8;
  int iStack_15e4;
  undefined4 local_d70;
  undefined2 local_d6c;
  short local_d6a;
  int local_d68 [15];
  undefined4 local_d2c;
  undefined1 auStack_cf8 [3080];
  uint local_f0 [4];
  undefined1 auStack_e0 [16];
  uint local_d0;
  long local_b0;
  
  auVar20 = FUN_00117b94();
  __string = auVar20._8_8_;
  piVar15 = auVar20._0_8_;
  *(undefined8 *)(unaff_x29 + -8) = *(undefined8 *)(unaff_x27 + 0x28);
  if ((((piVar15 == (int *)0x0) || (param_3 == (uint *)0x0)) || (__string == (char *)0x0)) ||
     ((*piVar15 < 0 || (in_ZR = *__string == '/', !(bool)in_ZR)))) {
    puVar17 = (uint *)__errno();
    uVar14 = 0x16;
LAB_00116ed8:
    *puVar17 = uVar14;
    uVar19 = 0xffffffff;
    goto LAB_00116ee0;
  }
  *param_3 = 0xffffffff;
  sVar16 = strnlen(__string,0x401);
  if (sVar16 - 0x401 < 0xfffffffffffffbff || sVar16 == 0) {
    in_ZR = sVar16 == 0;
    uVar14 = 2;
    if (!(bool)in_ZR) {
      uVar14 = 0x24;
    }
    puVar17 = (uint *)__errno();
    uVar19 = 0xffffffff;
    *puVar17 = uVar14;
    goto LAB_00116ee0;
  }
  memset(local_d68,0,0xc70);
  local_d6a = 0x28;
  local_d2c = (undefined4)sVar16;
  __memcpy_chk(auStack_cf8,__string,sVar16,0xc00);
  in_ZR = piVar15[1] == -1;
  if ((bool)in_ZR) {
    puVar17 = (uint *)__errno();
    uVar14 = 0x4b;
    goto LAB_00116ed8;
  }
  local_d70 = 0x31444254;
  local_d68[0] = piVar15[1] + 1;
  piVar15[1] = local_d68[0];
  uVar19 = 0xffffffff;
  local_d6c = 1;
  puVar17 = (uint *)FUN_001175b8(*piVar15,&local_d70,0xc78,0xffffffff);
  iVar10 = local_d68[0];
  sVar4 = local_d6a;
  if ((int)puVar17 != 0) goto LAB_00116ee0;
  local_f0[0] = 0xffffffff;
  puVar17 = (uint *)FUN_00117758(*piVar15,&local_1600,0x888,local_f0);
  uVar14 = local_f0[0];
  if ((int)puVar17 != 0) goto LAB_00116ee0;
  in_ZR = ((local_15f8 == iVar10 && local_15fa == sVar4) && local_15fc == 1) &&
          local_1600 == 0x31444254;
  if ((!(((local_15f8 == iVar10 && local_15fa == sVar4) && local_15fc == 1) &&
        local_1600 == 0x31444254)) ||
     (in_ZR = (local_15e8 == 0 && local_15f4 < 0x1000) && (iStack_15e4 == 0 && local_15ec == 0),
     !((local_15e8 == 0 && local_15f4 < 0x1000) && (iStack_15e4 == 0 && local_15ec == 0)))) {
LAB_001171ac:
    FUN_001179c0(local_f0[0]);
    local_15f4 = 0x47;
  }
  else {
    if (local_15f4 == 0) {
      in_ZR = local_f0[0] < 0x80000000 && local_15f0 == 1;
      if (local_f0[0] < 0x80000000 && local_15f0 == 1) {
        iVar10 = fstat(local_f0[0],(stat *)auStack_e0);
        if (iVar10 == 0) {
          uVar11 = FUN_00117bec(0x337f9151,uVar14);
          uVar12 = FUN_00117bec(0x7fc455ba,uVar14);
          puVar17 = (uint *)FUN_00117bec(0xc1b55849,uVar14);
          bVar5 = (uVar11 & 0x200000) != 0;
          bVar6 = (uVar11 & 3) == 1;
          uVar13 = (uint)puVar17;
          bVar3 = 0x7fffffff < uVar13;
          bVar7 = uVar12 == 0xffffffff;
          bVar9 = ((((!bVar5 && !bVar6) && uVar13 != 0xffffffff) &&
                   ((bVar5 || bVar6) || -2 < (int)uVar13)) && (int)(uVar12 + 1) < 0) !=
                  ((((!bVar5 && !bVar6) && uVar13 != 0xffffffff) &&
                   ((bVar5 || bVar6) || -2 < (int)uVar13)) && SBORROW4(uVar12,-1));
          bVar8 = (local_d0 & 0xf000) != 0x8000;
          bVar1 = ((((((!bVar5 && !bVar6) && !bVar3) && !bVar7) && !bVar9) && !bVar8) &&
                  (int)(uVar11 + 1) < 0) !=
                  ((((((!bVar5 && !bVar6) && !bVar3) && !bVar7) && !bVar9) && !bVar8) &&
                  SBORROW4(uVar11,-1));
          in_ZR = (((((((bVar5 || bVar6) || bVar3) || bVar7) || bVar9) || bVar8) ||
                   uVar11 == 0xffffffff) || bVar1) || local_b0 == 0;
          if (((((((((!bVar5 && !bVar6) && !bVar3) && !bVar7) && !bVar9) && !bVar8) &&
                uVar11 != 0xffffffff) && !bVar1) && 0 < local_b0) &&
             (bVar9 = (uVar12 & 1) == 0, in_ZR = uVar13 != 0xf || bVar9, uVar13 == 0xf && !bVar9)) {
            uVar19 = 0;
            *param_3 = uVar14;
            goto LAB_00116ee0;
          }
          puVar18 = (undefined4 *)__errno();
          FUN_00117c00(0x83abb41e);
        }
        else {
          puVar18 = (undefined4 *)__errno();
        }
        uVar2 = *puVar18;
        uVar14 = close(uVar14);
        puVar17 = (uint *)(ulong)uVar14;
        *puVar18 = uVar2;
        goto LAB_00116ee0;
      }
      goto LAB_001171ac;
    }
    if (-1 < (int)local_f0[0]) goto LAB_001171ac;
    in_ZR = (local_15f0 & 0xfffffffb) == 0;
    if (!(bool)in_ZR) goto LAB_001171ac;
  }
  puVar17 = (uint *)__errno();
  *puVar17 = local_15f4;
LAB_00116ee0:
  FUN_00117bf4(*(undefined8 *)(unaff_x27 + 0x28),puVar17);
  if (!(bool)in_ZR) {
                    /* WARNING: Subroutine does not return */
    __stack_chk_fail();
  }
  FUN_00117b50(uVar19);
  return;
}



===== FUNCTION 00117240 FUN_00117240 =====

void FUN_00117240(char *param_1,undefined4 *param_2)

{
  byte bVar1;
  long lVar2;
  undefined1 in_ZR;
  bool bVar3;
  byte *__nptr;
  undefined8 uVar4;
  int *piVar5;
  ulong uVar6;
  byte *local_60 [3];
  undefined8 local_48;
  
  lVar2 = tpidr_el0;
  local_48 = *(undefined8 *)(lVar2 + 0x28);
  __nptr = (byte *)getenv(param_1);
  if ((param_2 != (undefined4 *)0x0) && (__nptr != (byte *)0x0)) {
    bVar1 = *__nptr;
    in_ZR = bVar1 == 0x2d;
    if ((0x2d < bVar1) ||
       (in_ZR = (1L << ((ulong)bVar1 & 0x3f) & 0x280000000001U) == 0, (bool)in_ZR)) {
      piVar5 = (int *)__errno();
      *piVar5 = 0;
      uVar6 = strtoul((char *)__nptr,(char **)local_60,10);
      if (((*piVar5 == 0) && (in_ZR = 1, local_60[0] != __nptr)) &&
         (bVar3 = uVar6 >> 0x20 == 0, in_ZR = bVar3 && *local_60[0] == 0, bVar3 && *local_60[0] == 0
         )) {
        uVar4 = 0;
        *param_2 = (int)uVar6;
      }
      else {
        uVar4 = 0xffffffff;
        *piVar5 = 0x47;
      }
      goto LAB_001172bc;
    }
  }
  __errno();
  FUN_00117c00(0xd2b6a7a4);
  uVar4 = 0xffffffff;
LAB_001172bc:
  FUN_00117bf4(*(undefined8 *)(lVar2 + 0x28),uVar4);
  if ((bool)in_ZR) {
    return;
  }
                    /* WARNING: Subroutine does not return */
  __stack_chk_fail();
}



===== FUNCTION 00117360 FUN_00117360 =====

void FUN_00117360(void)

{
  undefined1 in_ZR;
  int iVar1;
  int iVar2;
  uint uVar3;
  undefined8 uVar4;
  undefined4 *puVar5;
  int extraout_w1;
  undefined8 extraout_x1;
  undefined8 extraout_x1_00;
  sockaddr *__addr;
  sockaddr *__addr_00;
  socklen_t *__len;
  undefined4 uVar6;
  long unaff_x27;
  long unaff_x29;
  int local_1a0 [4];
  int local_190 [4];
  int local_180 [4];
  uint local_170;
  stat sStack_160;
  
  iVar1 = FUN_00117b94();
  *(undefined8 *)(unaff_x29 + -8) = *(undefined8 *)(unaff_x27 + 0x28);
  if ((-1 < iVar1) && (iVar2 = fstat(iVar1,&sStack_160), iVar2 == 0)) {
    in_ZR = ((uint)sStack_160.st_nlink & 0xf000) == 0xc000;
    if (!(bool)in_ZR) {
LAB_001174a4:
      uVar6 = 0x5b;
LAB_001174a8:
      puVar5 = (undefined4 *)__errno();
      uVar4 = 0xffffffff;
      *puVar5 = uVar6;
      goto LAB_00117404;
    }
    uVar3 = FUN_00117bec(0x494be2e0,iVar1);
    if (-1 < (int)uVar3) {
      in_ZR = (uint)(extraout_w1 == 0) == (uVar3 & 1);
      if ((bool)in_ZR) {
LAB_0011751c:
        uVar6 = 0x47;
        goto LAB_001174a8;
      }
      iVar2 = FUN_00117c0c(4,iVar1,extraout_x1,3,local_1a0,local_180);
      if (iVar2 == 0) {
        in_ZR = local_1a0[0] == 5 && local_180[0] == 4;
        if (local_1a0[0] != 5 || local_180[0] != 4) goto LAB_001174a4;
        __len = (socklen_t *)0x1e;
        iVar2 = FUN_00117c0c(4,iVar1,extraout_x1_00,0x1e,local_190,local_180);
        if (iVar2 == 0) {
          in_ZR = local_190[0] == 0 && local_180[0] == 4;
          if (local_190[0] != 0 || local_180[0] != 4) goto LAB_0011751c;
          iVar2 = FUN_00117b6c(0x47ad1b43,0,iVar1);
          iVar2 = getsockname(iVar2,__addr,__len);
          if (iVar2 == 0) {
            in_ZR = (short)sStack_160.__unused[1] == 1 && local_170 == 2;
            if ((short)sStack_160.__unused[1] == 1 && 1 < local_170) {
              iVar1 = FUN_00117b6c(0x14d520a,0,iVar1);
              iVar1 = getpeername(iVar1,__addr_00,__len);
              if (iVar1 != 0) goto LAB_00117400;
              in_ZR = (short)sStack_160.__unused[1] == 1 && local_170 == 2;
              if ((short)sStack_160.__unused[1] == 1 && 1 < local_170) {
                uVar4 = 0;
                goto LAB_00117404;
              }
            }
            uVar6 = 0x61;
            goto LAB_001174a8;
          }
        }
      }
    }
  }
LAB_00117400:
  uVar4 = 0xffffffff;
LAB_00117404:
  FUN_00117bf4(*(undefined8 *)(unaff_x27 + 0x28),uVar4);
  if ((bool)in_ZR) {
    FUN_00117b50();
    return;
  }
                    /* WARNING: Subroutine does not return */
  __stack_chk_fail();
}



===== FUNCTION 001175b8 FUN_001175b8 =====

void FUN_001175b8(int param_1,void *param_2,size_t param_3,uint param_4)

{
  long lVar1;
  undefined1 in_ZR;
  undefined1 uVar2;
  size_t sVar3;
  undefined8 uVar4;
  msghdr local_d0;
  undefined8 local_90;
  undefined8 local_88;
  ulong local_80;
  iovec local_70;
  undefined8 local_58;
  
  lVar1 = tpidr_el0;
  local_58 = *(undefined8 *)(lVar1 + 0x28);
  if ((int)param_4 < 0) {
    do {
      uVar2 = in_ZR;
      sVar3 = sendto(param_1,param_2,param_3,0x4000,(sockaddr *)0x0,0);
      if (-1 < (long)sVar3) break;
      __errno();
      FUN_00117bd8();
      in_ZR = 1;
    } while ((bool)uVar2);
  }
  else {
    local_d0.msg_namelen = 0;
    local_d0._12_4_ = 0;
    local_d0.msg_name = (void *)0x0;
    local_d0.msg_iovlen = 1;
    local_d0.msg_flags = 0;
    local_d0._52_4_ = 0;
    local_80 = (ulong)param_4;
    local_d0.msg_controllen = 0x18;
    local_88 = 0x100000001;
    local_90 = 0x14;
    local_d0.msg_iov = &local_70;
    local_d0.msg_control = &local_90;
    local_70.iov_base = param_2;
    local_70.iov_len = param_3;
    do {
      uVar2 = in_ZR;
      sVar3 = sendmsg(param_1,&local_d0,0x4000);
      if (-1 < (long)sVar3) break;
      __errno();
      FUN_00117bd8();
      in_ZR = 1;
    } while ((bool)uVar2);
  }
  uVar2 = sVar3 == param_3;
  if ((bool)uVar2) {
    uVar4 = 0;
  }
  else {
    if (-1 < (long)sVar3) {
      __errno();
      FUN_00117c00(0x86627d92);
    }
    uVar4 = 0xffffffff;
  }
  FUN_00117bf4(*(undefined8 *)(lVar1 + 0x28),uVar4);
  if (!(bool)uVar2) {
                    /* WARNING: Subroutine does not return */
    __stack_chk_fail();
  }
  return;
}



===== FUNCTION 00117758 FUN_00117758 =====

void FUN_00117758(undefined8 param_1,undefined8 param_2,size_t param_3,undefined4 *param_4)

{
  undefined1 in_ZR;
  undefined1 uVar1;
  int __fd;
  size_t sVar2;
  cmsghdr *__cmsg;
  void *__s;
  undefined8 uVar3;
  uint uVar4;
  long unaff_x24;
  undefined4 uVar5;
  long unaff_x29;
  msghdr local_d0;
  cmsghdr local_90;
  undefined8 local_80;
  undefined8 uStack_78;
  iovec local_70;
  
  __fd = FUN_00117bb8();
  *(undefined8 *)(unaff_x29 + -8) = *(undefined8 *)(unaff_x24 + 0x28);
  if ((__s == (void *)0x0) || (param_4 == (undefined4 *)0x0)) {
    __errno();
    uVar3 = 0x4d9b7f82;
LAB_00117978:
    FUN_00117c00(uVar3);
  }
  else {
    *param_4 = 0xffffffff;
    memset(__s,0,param_3);
    local_90.cmsg_level = 0;
    local_90.cmsg_type = 0;
    local_90.cmsg_len = 0;
    uStack_78 = 0;
    local_80 = 0;
    local_d0.msg_iovlen = 1;
    local_d0.msg_namelen = 0;
    local_d0._12_4_ = 0;
    local_d0.msg_name = (void *)0x0;
    local_d0.msg_controllen = 0x20;
    local_d0._48_8_ = 0;
    local_d0.msg_iov = &local_70;
    local_d0.msg_control = &local_90;
    local_70.iov_base = __s;
    local_70.iov_len = param_3;
    do {
      uVar1 = in_ZR;
      sVar2 = recvmsg(__fd,&local_d0,0x40000000);
      if (-1 < (long)sVar2) break;
      __errno();
      FUN_00117bd8();
      in_ZR = 1;
    } while ((bool)uVar1);
    if ((sVar2 == param_3) && (((ulong)(uint)local_d0.msg_flags & 0x28) == 0)) {
      uVar4 = 0;
      uVar5 = 0xffffffff;
      __cmsg = local_d0.msg_control;
      if (local_d0.msg_controllen < 0x10) {
        __cmsg = (cmsghdr *)0x0;
      }
      for (; __cmsg != (cmsghdr *)0x0; __cmsg = __cmsg_nxthdr(&local_d0,__cmsg)) {
        in_ZR = __cmsg->cmsg_level == 1;
        if (((!(bool)in_ZR) || (in_ZR = __cmsg->cmsg_type == 1, !(bool)in_ZR)) ||
           (in_ZR = __cmsg->cmsg_len == 0x14, !(bool)in_ZR)) {
          FUN_00117c34();
          __errno();
          uVar3 = 0x2fec74ae;
          goto LAB_00117978;
        }
        uVar5 = (undefined4)__cmsg[1].cmsg_len;
        uVar4 = uVar4 + 1;
      }
      in_ZR = uVar4 == 1;
      if (uVar4 < 2) {
        uVar3 = 0;
        in_ZR = uVar4 == 1;
        if (!(bool)in_ZR) {
          uVar5 = 0xffffffff;
        }
        *param_4 = uVar5;
        goto LAB_00117980;
      }
      FUN_00117c34();
      __errno();
      uVar3 = 0x3b1ac517;
      goto LAB_00117978;
    }
    in_ZR = 0;
    if (-1 < (long)sVar2) {
      FUN_00117c34();
      __errno();
      uVar3 = 0xd8c1a01d;
      goto LAB_00117978;
    }
  }
  uVar3 = 0xffffffff;
LAB_00117980:
  FUN_00117bf4(*(undefined8 *)(unaff_x24 + 0x28),uVar3);
  if ((bool)in_ZR) {
    FUN_00117b50();
    return;
  }
                    /* WARNING: Subroutine does not return */
  __stack_chk_fail();
}



===== FUNCTION 00117bec FUN_00117bec =====

int FUN_00117bec(int param_1)

{
  int iVar1;
  uint in_w8;
  uint in_w9;
  
  iVar1 = fcntl(param_1,in_w9 ^ in_w8);
  return iVar1;
}



===== FUNCTION 00117dc8 FUN_00117dc8 =====

void FUN_00117dc8(void)

{
  long lVar1;
  int iVar2;
  int iVar3;
  char *__nptr;
  int *piVar4;
  ulong uVar5;
  char *local_50 [3];
  long local_38;
  
  lVar1 = tpidr_el0;
  local_38 = *(long *)(lVar1 + 0x28);
  if (DAT_0012fa3c == 0) {
    DAT_0012f070 = DAT_0012f050 ^ 0x34;
    DAT_0012f071 = DAT_0012f051 ^ 0x66;
    DAT_0012f072 = DAT_0012f052 ^ 0x8d;
    DAT_0012f073 = DAT_0012f053 ^ 0x29;
    DAT_0012f074 = DAT_0012f054 ^ 0x2c;
    DAT_0012f075 = DAT_0012f055 ^ 0x47;
    DAT_0012f076 = DAT_0012f056 ^ 0x4c;
    DAT_0012f077 = DAT_0012f057 ^ 0x45;
    DAT_0012f078 = DAT_0012f058 ^ 0x83;
    DAT_0012f079 = DAT_0012f059 ^ 0xa4;
    DAT_0012f07a = DAT_0012f05a ^ 0x73;
    DAT_0012f07b = DAT_0012f05b ^ 0x5b;
    DAT_0012f07c = DAT_0012f05c ^ 5;
    DAT_0012f07d = DAT_0012f05d ^ 0x2e;
    DAT_0012f07e = DAT_0012f05e ^ 0xa2;
    DAT_0012f07f = DAT_0012f05f ^ 0x38;
    DAT_0012f080 = DAT_0012f060 ^ 0x26;
    DAT_0012f081 = DAT_0012f061 ^ 0x1c;
    DAT_0012f082 = DAT_0012f062 ^ 0xae;
    DAT_0012f083 = DAT_0012f063 ^ 0xe6;
    DAT_0012f084 = DAT_0012f064 ^ 0x37;
  }
  DAT_0012fa3c = 1;
  __nptr = getenv((char *)&DAT_0012f070);
  if ((__nptr != (char *)0x0) && (*__nptr != '\0')) {
    piVar4 = (int *)__errno();
    *piVar4 = 0;
    uVar5 = strtol(__nptr,local_50,10);
    if ((*piVar4 == 0) &&
       ((local_50[0] != __nptr && ((uVar5 & 0xffffffff80000000) == 0 && *local_50[0] == '\0')))) {
      iVar3 = fcntl((int)uVar5,1);
      iVar2 = 2;
      if (-1 < iVar3) {
        iVar2 = (int)uVar5;
      }
      goto LAB_00117fcc;
    }
  }
  iVar2 = 2;
LAB_00117fcc:
  if (*(long *)(lVar1 + 0x28) != local_38) {
                    /* WARNING: Subroutine does not return */
    __stack_chk_fail(iVar2);
  }
  return;
}



===== FUNCTION 0011f208 _INIT_0 =====

void _INIT_0(void)

{
  undefined4 uVar1;
  int iVar2;
  uint uVar3;
  uint uVar4;
  undefined *puVar5;
  long extraout_x8;
  long extraout_x8_00;
  undefined8 extraout_x8_01;
  undefined8 extraout_x8_02;
  uint extraout_w9;
  long extraout_x9;
  long extraout_x9_00;
  uint extraout_w10;
  long extraout_x10;
  code *extraout_x11;
  uint extraout_w13;
  int *unaff_x22;
  undefined8 *unaff_x23;
  undefined8 *unaff_x27;
  long unaff_x29;
  
  FUN_001256a4();
  FUN_001257ac();
  uVar3 = (extraout_w9 + extraout_w10) -
          ((extraout_w13 | 2) ^ extraout_w13) * (extraout_w9 & extraout_w10);
  *(uint *)(extraout_x8 + -0x10) =
       ((uVar3 ^ 0xffffffff | 0x91c7e7a) + uVar3 + 1 & 0x1cb7e8a2) + 0x5bf02ce9;
  FUN_0012571c();
  puVar5 = PTR_dlclose_00129da0;
  *(undefined4 *)(extraout_x8_00 + -0x10) = 0xe8d8cdca;
  *(int **)(extraout_x9 + -0x10) = unaff_x22;
  do {
    while( true ) {
      while( true ) {
        while( true ) {
          while( true ) {
            while( true ) {
              while( true ) {
                while( true ) {
                  while( true ) {
                    while( true ) {
                      while( true ) {
                        while( true ) {
                          iVar2 = *unaff_x22;
                          if (iVar2 != -0x7c752469) break;
                          DAT_0012fa40 = FUN_0011fc70;
                          DAT_0012fa48 = puVar5;
                          DAT_0012fa50 = FUN_00120c70;
                          DAT_0012fa58 = FUN_00120d84;
                          DAT_0012fa60 = PTR_dladdr_00129ed0;
                          *(undefined4 *)*unaff_x23 = 0x6324e1b0;
                        }
                        if (iVar2 != -0x74d36f3f) break;
                        uVar3 = (DAT_0012f5d4 ^ 0xc189fe5f) & (DAT_0012f5d8 ^ 0xf7165175);
                        uVar3 = ((uVar3 ^ 0xffffffff) & 0xb3c78b43 | uVar3 & 0x4c3874bc) ^
                                0x12b60190 | uVar3 & 0xe971daf7;
                        uVar1 = 0x2e906e70;
                        if (((uVar3 ^ 0xffffffff) & 0xa0382591) *
                            ((uVar3 | 0x49405266) & 0x5ec78a6c) +
                            (uVar3 | 0xe97877f7) * ((uVar3 | 0x49405266) & 0xa1387593) == 0x2664eee4
                           ) {
                          uVar1 = 0x452010ad;
                        }
                        *(undefined4 *)*unaff_x23 = uVar1;
                      }
                      if (iVar2 != -0x63c779d6) break;
                      *(undefined4 *)*unaff_x23 = 0x8b2c90c1;
                    }
                    if (iVar2 != -0x17273236) break;
                    uVar1 = 0x6324e1b0;
                    if (0xb16d892c < **(uint **)(unaff_x29 + -8)) {
                      uVar1 = 0x838adb97;
                    }
                    *(undefined4 *)*unaff_x23 = uVar1;
                  }
                  if (iVar2 != -0x6aa5b01) break;
                  uVar1 = 0x565f1ff;
                  if (0xe5f7e69a <
                      (((DAT_0012f5c4 ^ 0x1347cb32) - (DAT_0012f5c8 ^ 0x2eecfee0) & 0x7abfea27) +
                       0x7e40afad | 0x4c54e89)) {
                    uVar1 = 0x17c07e97;
                  }
                  *(undefined4 *)*unaff_x23 = uVar1;
                }
                if (iVar2 != 0x565f1ff) break;
                DAT_0012fa68 = 0;
                DAT_0012fa70 = 0;
                DAT_0012fa78 = PTR_dl_iterate_phdr_00129e68;
                DAT_0012fa80 = 0;
                DAT_0012fa88 = 0;
                DAT_0012fa90 = 0;
                uVar3 = DAT_0012f5d0 ^ 0x23f2b17d;
                uVar4 = DAT_0012f5cc ^ 0xf291e855;
                DAT_0012fa98 = PTR_calloc_00129dc0;
                DAT_0012faa0 = PTR_free_00129db8;
                DAT_0012faa8 = PTR_mallinfo_00129e70;
                uVar3 = (uVar4 & (DAT_0012f5d0 ^ 0xdc0d4e82)) * (uVar3 & (DAT_0012f5cc ^ 0xd6e17aa))
                        + (uVar4 | uVar3) * (uVar4 & uVar3);
                DAT_0012fab0 = PTR_malloc_00129db0;
                DAT_0012fab8 = PTR_malloc_usable_size_00129e78;
                DAT_0012fac0 = PTR_memalign_00129dc8;
                DAT_0012fac8 = PTR_posix_memalign_00129e80;
                DAT_0012fad0 = 0;
                DAT_0012fad8 = PTR_realloc_00129e88;
                DAT_0012fae0 = 0;
                DAT_0012fae8 = FUN_0012108c;
                DAT_0012faf0 = PTR_pthread_key_create_00129e90;
                DAT_0012faf8 = PTR_pthread_key_delete_00129e98;
                DAT_0012fb00 = PTR_pthread_getspecific_00129ea0;
                DAT_0012fb08 = PTR_pthread_setspecific_00129ea8;
                DAT_0012fb10 = FUN_0012126c;
                DAT_0012fb18 = FUN_00121400;
                DAT_0012fb20 = FUN_001215f8;
                DAT_0012fb28 = PTR_pthread_atfork_00129eb0;
                DAT_0012fb30 = PTR_pthread_create_00129ec0;
                DAT_0012fb38 = PTR___pthread_cleanup_push_00129eb8;
                DAT_0012fb40 = PTR___pthread_cleanup_pop_00129ec8;
                uVar1 = 0x9c38862a;
                if (0xe05d4e52 <
                    ((uVar3 & 0x8042dafb) + (uVar3 & 0x1233) * -2 + 0x3b083633) / 0x7f24202d) {
                  uVar1 = 0x17c07e97;
                }
                *(undefined4 *)*unaff_x23 = uVar1;
                *unaff_x27 = &DAT_0012fb48;
              }
              if (iVar2 != 0x17c07e97) break;
              DAT_0012fa68 = 0;
              DAT_0012fa70 = 0;
              DAT_0012fa88 = 0;
              DAT_0012fa90 = 0;
              DAT_0012fa78 = PTR_dl_iterate_phdr_00129e68;
              DAT_0012fa80 = 0;
              DAT_0012fa98 = PTR_calloc_00129dc0;
              DAT_0012faa0 = PTR_free_00129db8;
              DAT_0012faa8 = PTR_mallinfo_00129e70;
              DAT_0012fab0 = PTR_malloc_00129db0;
              DAT_0012fab8 = PTR_malloc_usable_size_00129e78;
              DAT_0012fac0 = PTR_memalign_00129dc8;
              DAT_0012fac8 = PTR_posix_memalign_00129e80;
              DAT_0012fad0 = 0;
              DAT_0012fad8 = PTR_realloc_00129e88;
              DAT_0012fae0 = 0;
              DAT_0012fae8 = FUN_0012108c;
              DAT_0012faf0 = PTR_pthread_key_create_00129e90;
              DAT_0012faf8 = PTR_pthread_key_delete_00129e98;
              DAT_0012fb00 = PTR_pthread_getspecific_00129ea0;
              DAT_0012fb08 = PTR_pthread_setspecific_00129ea8;
              DAT_0012fb10 = FUN_0012126c;
              DAT_0012fb18 = FUN_00121400;
              DAT_0012fb20 = FUN_001215f8;
              DAT_0012fb28 = PTR_pthread_atfork_00129eb0;
              DAT_0012fb30 = PTR_pthread_create_00129ec0;
              DAT_0012fb38 = PTR___pthread_cleanup_push_00129eb8;
              DAT_0012fb40 = PTR___pthread_cleanup_pop_00129ec8;
              *(undefined4 *)*unaff_x23 = 0x565f1ff;
            }
            if (iVar2 != 0x18f0fa56) break;
            *(undefined4 *)*unaff_x23 = 0xf955a4ff;
          }
          if (iVar2 != 0x2e906e70) break;
          *(undefined **)*unaff_x27 = PTR_pthread_exit_00129dd0;
          FUN_00125764(PTR_pthread_kill_00129de0);
          DAT_0012fb68 = *(undefined **)(extraout_x10 + 0xdd8);
          DAT_0012fb70 = PTR_pthread_getschedparam_00129de8;
          uVar3 = *(uint *)(extraout_x9_00 + 0x5e0) ^ 0x16e7b94e;
          uVar4 = 0;
          if (uVar3 != 0) {
            uVar4 = (DAT_0012f5dc ^ 0x3ed31fd1) / uVar3;
          }
          DAT_0012fb78 = PTR_pthread_setschedparam_00129df0;
          DAT_0012fb80 = PTR_pthread_setname_np_00129df8;
          DAT_0012fb88 = PTR_pthread_getattr_np_00129e00;
          DAT_0012fb90 = PTR_getpid_00129e08;
          DAT_0012fb98 = PTR_gettid_00129e10;
          DAT_0012fba0 = PTR_pthread_gettid_np_00129e18;
          DAT_0012fba8 = PTR_fork_00129e20;
          DAT_0012fbb0 = PTR_clone_00129e28;
          DAT_0012fbc8 = 0;
          DAT_0012fbb8 = PTR_exit_00129e30;
          DAT_0012fbc0 = 0;
          DAT_0012fbd0 = PTR_getaddrinfo_00129e38;
          DAT_0012fbd8 = PTR_gethostbyname_00129e40;
          DAT_0012fbe0 = PTR_gethostbyname2_00129e48;
          DAT_0012fbe8 = PTR_gethostbyaddr_00129e50;
          DAT_0012fbf0 = PTR_getnameinfo_00129e58;
          uVar3 = uVar4 / 0xbe0887f6 + 0xa36585a7;
          DAT_0012fbf8 = PTR_pthread_self_00129e60;
          DAT_0012fc00 = FUN_0012176c;
          DAT_0012fc10 = FUN_00122b90;
          DAT_0012fc18 = FUN_00123330;
          DAT_0012fc20 = FUN_00123610;
          DAT_0012fb60 = extraout_x8_01;
          DAT_0012fc08 = extraout_x11;
          DAT_0012fc38 = FUN_0012579c();
          DAT_0012fc40 = FUN_00124584;
          DAT_0012fc48 = FUN_00124e2c;
          DAT_0012fc50 = 0;
          uVar1 = 0x452010ad;
          if (((uVar3 ^ 0xffffffff) & 0x54984212) * (uVar3 & 0xa340818d) +
              (uVar3 | 0x54bd4632) * (uVar3 & 0x250422) < 0x61b429d8) {
            uVar1 = 0xd523fcfe;
          }
          *(undefined4 *)*unaff_x23 = uVar1;
        }
        if (iVar2 != 0x452010ad) break;
        *(undefined **)*unaff_x27 = PTR_pthread_exit_00129dd0;
        FUN_00125764(PTR_pthread_kill_00129de0);
        DAT_0012fb68 = PTR_pthread_getcpuclockid_00129dd8;
        DAT_0012fb70 = PTR_pthread_getschedparam_00129de8;
        DAT_0012fb78 = PTR_pthread_setschedparam_00129df0;
        DAT_0012fb80 = PTR_pthread_setname_np_00129df8;
        DAT_0012fb88 = PTR_pthread_getattr_np_00129e00;
        DAT_0012fb90 = PTR_getpid_00129e08;
        DAT_0012fb98 = PTR_gettid_00129e10;
        DAT_0012fba0 = PTR_pthread_gettid_np_00129e18;
        DAT_0012fba8 = PTR_fork_00129e20;
        DAT_0012fbb0 = PTR_clone_00129e28;
        DAT_0012fbc8 = 0;
        DAT_0012fbb8 = PTR_exit_00129e30;
        DAT_0012fbc0 = 0;
        DAT_0012fbd0 = PTR_getaddrinfo_00129e38;
        DAT_0012fbd8 = PTR_gethostbyname_00129e40;
        DAT_0012fbe0 = PTR_gethostbyname2_00129e48;
        DAT_0012fbe8 = PTR_gethostbyaddr_00129e50;
        DAT_0012fbf0 = PTR_getnameinfo_00129e58;
        DAT_0012fbf8 = PTR_pthread_self_00129e60;
        DAT_0012fc00 = FUN_0012176c;
        DAT_0012fc08 = FUN_001224fc;
        DAT_0012fc10 = FUN_00122b90;
        DAT_0012fc18 = FUN_00123330;
        DAT_0012fc20 = FUN_00123610;
        DAT_0012fb60 = extraout_x8_02;
        DAT_0012fc38 = FUN_0012579c();
        DAT_0012fc40 = FUN_00124584;
        DAT_0012fc48 = FUN_00124e2c;
        DAT_0012fc50 = 0;
        *(undefined4 *)*unaff_x23 = 0x2e906e70;
      }
      if (iVar2 != 0x6324e1b0) break;
      DAT_0012fa40 = FUN_0011fc70;
      DAT_0012fa48 = puVar5;
      uVar3 = (DAT_0012f5bc ^ 0xe7247d85) - (DAT_0012f5c0 ^ 0x52c487f1);
      DAT_0012fa50 = FUN_00120c70;
      DAT_0012fa58 = FUN_00120d84;
      DAT_0012fa60 = PTR_dladdr_00129ed0;
      uVar1 = 0x18f0fa56;
      if (((uVar3 ^ 0xffffffff) & 0xe88c781c) * (uVar3 & 0x177387e3) +
          (uVar3 | 0xe88c781c) * (uVar3 & 0xe88c781c) + 0xcd743bcd < 0x5d196095) {
        uVar1 = 0x838adb97;
      }
      *(undefined4 *)*unaff_x23 = uVar1;
    }
  } while (iVar2 != -0x2adc0302);
  FUN_00125638();
  return;
}


