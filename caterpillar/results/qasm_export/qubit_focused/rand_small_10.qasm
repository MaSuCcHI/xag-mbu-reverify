OPENQASM 2.0;
include "qelib1.inc";
qreg q[6];
creg c[1];
ccx q[1], q[3], q[4];
ccx q[1], q[4], q[5];
ccx q[1], q[3], q[4];
