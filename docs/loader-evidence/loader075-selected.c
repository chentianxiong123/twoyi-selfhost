IMAGE_BASE 00100000

===== ELF 16350 -> 0011634c FUN_0011634c =====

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



===== ELF 16520 -> 00116520 FUN_00116520 =====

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



===== ELF 17240 -> 00117240 FUN_00117240 =====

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



===== ELF 16c4c -> 00116520 FUN_00116520 =====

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



===== ELF 175b8 -> 001175b8 FUN_001175b8 =====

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



===== ELF 17758 -> 00117758 FUN_00117758 =====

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


