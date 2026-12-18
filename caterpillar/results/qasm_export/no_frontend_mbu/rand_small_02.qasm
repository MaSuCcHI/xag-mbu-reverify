OPENQASM 2.0;
include "qelib1.inc";
qreg q[5];
creg c[1];
x q[3];
ccx q[0], q[3], q[4];
x q[3];
