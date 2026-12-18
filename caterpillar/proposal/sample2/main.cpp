
#include <fmt/format.h>
#include <stdio.h>

#include <caterpillar/caterpillar.hpp>
#include <caterpillar/details/utils.hpp>
#include <caterpillar/structures/stg_gate.hpp>
#include <caterpillar/synthesis/decompose_with_ands.hpp>
#include <caterpillar/synthesis/lhrs.hpp>
#include <caterpillar/synthesis/strategies/bennett_mapping_strategy.hpp>
#include <caterpillar/synthesis/strategies/xag_mapping_strategy.hpp>
#include <caterpillar/synthesis/strategies/abstract_xag_mapping_strategy.hpp>
#include <caterpillar/synthesis/strategies/proposal2_mapping_strategy.hpp>
#include <caterpillar/synthesis/xag_tracer.hpp>
#include <caterpillar/verification/circuit_to_logic_network.hpp>
#include <fstream>
#include <iostream>
#include <tuple>
#include <kitty/dynamic_truth_table.hpp>
#include <lorina/verilog.hpp>
#include <mockturtle/algorithms/cleanup.hpp>
#include <mockturtle/algorithms/simulation.hpp>
#include <mockturtle/io/write_dot.hpp>
#include <mockturtle/io/write_verilog.hpp>
#include <mockturtle/mockturtle.hpp>
#include <mockturtle/networks/xag.hpp>
#include <tweedledum/io/qasm.hpp>
#include <tweedledum/io/write_projectq.hpp>
#include <tweedledum/io/write_unicode.hpp>
#include <tweedledum/networks/netlist.hpp>


#include <vector>
#include <map>
#include <set>

using namespace std;
using namespace caterpillar;
using namespace mockturtle;
using namespace tweedledum;

/*
 ロジックネットワークから生成する．
*/


int main(){
    using namespace caterpillar;
    using namespace mockturtle;
    using namespace tweedledum;
    
    xag_network xag;
    
    string filename = "/Users/kei/Desktop/卒研/codes/tests_circuit/simple4.v";
    string filename1 = "/Users/kei/Desktop/卒研/codes/caterpillar/proposal/sample3/benchMarkFiles/cavlc_size_2018.blif_untilsat.v_complete.v";
    string filename2 ="/Users/kei/Desktop/卒研/codes/caterpillar/proposal/sample3/うまくいかないベンチマーク/voter_size_2018.blif_untilsat.v_complete.v";
    lorina::read_verilog(filename2, mockturtle::verilog_reader(xag));
    
    
    
    
    //     量子回路生成
    auto strategy = caterpillar::xag_mapping_strategy();
    auto strategy1 = caterpillar::proposal2_mapping_strategy();
    tweedledum::netlist<caterpillar::stg_gate> circ;
    caterpillar::logic_network_synthesis(circ, xag, strategy1);
    
    tweedledum::netlist<caterpillar::stg_gate> qcirc;

    print_mapping_strategy(strategy1);
    
//    ostringstream s1;
//    tweedledum::write_qasm(circ, s1);
//    std::cout << s1.str() << std::endl;
        
    return 0;
}
