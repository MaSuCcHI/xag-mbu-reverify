OPENQASM 2.0;
include "qelib1.inc";
qreg q[7];
creg c[1];
ccx q[0], q[3], q[5];
ccx q[3], q[4], q[6];
